#include <process/exec.h>
#include <core/cpu_sec.h>
#include <process/task.h>
#include <memory/paging.h>
#include <memory/mmap.h>
#include <memory/pmm.h>
#include <memory/kheap.h>
#include <fs/vfs.h>
#include <fs/chfs.h>
#include <fs/fd.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <core/isr.h>
#include <core/syscall.h>
#include <core/aslr.h>
#include <core/krand.h>
#include <string.h>

#define USER_CODE_BASE  0x1000000
#define USER_CODE_LIMIT ASLR_CODE_LIMIT   /* 3G: kod üst sınırı (stack min altı) */
#define USER_STACK_SIZE ASLR_STACK_SIZE

// 13A: ELF32
#define ELF_MAGIC0 0x7F
#define ELF_MAGIC1 'E'
#define ELF_MAGIC2 'L'
#define ELF_MAGIC3 'F'
#define ELF_CLASS_32 1
#define ELF_DATA_2LSB 1
#define ET_EXEC 2
#define PT_LOAD 1
struct elf32_ehdr {
    uint8_t e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint32_t e_entry;
    uint32_t e_phoff;
    uint32_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} __attribute__((packed));
struct elf32_phdr {
    uint32_t p_type;
    uint32_t p_offset;
    uint32_t p_vaddr;
    uint32_t p_paddr;
    uint32_t p_filesz;
    uint32_t p_memsz;
    uint32_t p_flags;
    uint32_t p_align;
} __attribute__((packed));

int exec_flat(const char* path, const char* args) {
    if (!path) return -1;
    int sz = chfs_get_size(path);
    if (sz < 0) {
        vga_puts("[12C] exec: file not found "); vga_puts(path); vga_puts("\n");
        serial_puts("[12C] exec not found "); serial_puts(path); serial_puts("\n");
        return -1;
    }
    if (sz > CHFS_DATABLOCKS * 512) {
        vga_puts("[12C] exec: file too large\n");
        return -1;
    }
    /* 19A: argümanları adres alanı yıkılmadan ÖNCE token'la + ölç (kargs kernel heap'te) */
    const char* tok[15]; /* argv[0]=path, en fazla 15 ek argüman */
    int ntok = 0;
    uint32_t strneed = 0;
    {
        int plen = strlen(path) + 1;
        strneed = (plen + 3) & ~3u;
        if (args) {
            const char* p = args;
            while (*p && ntok < 15) {
                while (*p == ' ') p++;
                if (!*p) break;
                const char* s = p;
                while (*p && *p != ' ') p++;
                tok[ntok++] = s;
                /* uzunluğu şimdiden hesapla (NUL sınırı p'de) */
                int L = 0;
                const char* q = s;
                while (q < p) { L++; q++; }
                strneed += (L + 1 + 3) & ~3u;
            }
            if (*p) {
                while (*p == ' ') p++;
                if (*p) return -1; /* 15'ten fazla argüman */
            }
        }
    }
    int argc19 = 1 + ntok;
    uint32_t need = 4 + (argc19 + 1) * 4 + strneed;
    if (need > 480) return -1;
    /* token sonlarını kopyala (stack'e yazarken NUL bitimleri gerekir) */
    char tokbuf[15][64];
    for (int i = 0; i < ntok; i++) {
        const char* s = tok[i];
        int L = 0;
        while (s[L] && s[L] != ' ') L++;
        if (L == 0 || L >= 64) return -1; /* boş/devasa token */
        for (int k = 0; k < L; k++) tokbuf[i][k] = s[k];
        tokbuf[i][L] = '\0';
        tok[i] = tokbuf[i];
    }
    /* 13A: dosyayı ÖNCE oku ve ELF'i doğrula (adres alanını yıkmadan önce).
     * Böylece bozuk/mesaj dışı bir dosya exec'i yarıda bırakıp süreci
     * bozmaz; ayrıca sınır kontrolleri burada yapılır. */
    char* file_buf = (char*)kmalloc(sz ? sz : 1);
    if (!file_buf) return -1;
    if (chfs_read_file(path, file_buf, sz) < 0) { kfree(file_buf); return -1; }
    struct elf32_ehdr* eh = (struct elf32_ehdr*)file_buf;
    int is_elf = ((uint32_t)sz >= sizeof(struct elf32_ehdr) &&
                  eh->e_ident[0] == ELF_MAGIC0 && eh->e_ident[1] == ELF_MAGIC1 &&
                  eh->e_ident[2] == ELF_MAGIC2 && eh->e_ident[3] == ELF_MAGIC3 &&
                  eh->e_ident[4] == ELF_CLASS_32);
    uint32_t entry = USER_CODE_BASE;
    if (is_elf) {
        if (eh->e_type != ET_EXEC || eh->e_phnum == 0 || eh->e_phnum > 16 ||
            eh->e_phentsize < sizeof(struct elf32_phdr) ||
            (uint32_t)eh->e_phoff > (uint32_t)sz ||
            (uint64_t)eh->e_phoff + (uint64_t)eh->e_phnum * eh->e_phentsize > (uint32_t)sz) {
            kfree(file_buf); return -1;
        }
        entry = eh->e_entry;
        if (entry < USER_CODE_BASE || entry >= USER_CODE_LIMIT) { kfree(file_buf); return -1; }
        for (int i = 0; i < eh->e_phnum; i++) {
            struct elf32_phdr* ph = (struct elf32_phdr*)(file_buf + eh->e_phoff + i*eh->e_phentsize);
            if (ph->p_type != PT_LOAD) continue;
            if (ph->p_filesz > ph->p_memsz) { kfree(file_buf); return -1; }
            /* 3B: W^X — yazılabilir+çalıştırılabilir segment reddedilir */
            if ((ph->p_flags & 0x1) && (ph->p_flags & 0x2)) { kfree(file_buf); return -1; }
            if (ph->p_offset > (uint32_t)sz ||
                ph->p_filesz > (uint32_t)sz - ph->p_offset) { kfree(file_buf); return -1; }
            if (ph->p_memsz == 0) continue;
            /* GÜVENLİK: yalnızca kullanıcı kod aralığı - aksi halde paylaşılan
             * çekirdek sayfa tablolarına (0-8MB) kullanıcı eşlemesi yazılırdı. */
            if (ph->p_vaddr < USER_CODE_BASE || ph->p_vaddr >= USER_CODE_LIMIT ||
                ph->p_memsz > USER_CODE_LIMIT - ph->p_vaddr) { kfree(file_buf); return -1; }
        }
    }

    struct task* cur = task_current();
    if (!cur || !cur->cr3) { kfree(file_buf); return -1; }

    uint32_t cr3 = cur->cr3;

    // 3G: Tüm eski VMA'ları ve kullanıcı bölgelerini temizle; eski stack
    // penceresi (ASLR tabanına göre 1MB aşağı dahil) tek seferde bırakılır.
    uint32_t old_stack_base = cur->user_stack_base;
    if (!old_stack_base) old_stack_base = 0x1400000u; /* eski sabit fallback */
    struct vm_area* v = cur->vmas;
    while (v) {
        struct vm_area* nxt = v->next;
        if (v->start != old_stack_base) {
            for (uint32_t va = v->start; va < v->end; va += 0x1000) {
                uint32_t phys = paging_get_phys(va);
                if (phys) pmm_free_frame(phys & ~0xFFF);
                paging_unmap_in_space(cr3, va);
            }
        }
        kfree(v);
        v = nxt;
    }
    cur->vmas = 0;

    for (int r = 0; r < cur->user_region_count; r++) {
        uint32_t base = cur->user_regions[r].base;
        uint32_t pages = cur->user_regions[r].pages;
        if (base == old_stack_base) continue;
        for (uint32_t i = 0; i < pages; i++) {
            uint32_t vaddr = base + i * 0x1000;
            uint32_t phys = paging_get_phys(vaddr);
            if (phys) pmm_free_frame(phys & ~0xFFF);
            paging_unmap_in_space(cr3, vaddr);
        }
    }
    cur->user_region_count = 0;
    /* Eski stack sayfaları (CoW paylaşımlıysa ref düşer) */
    {
        uint32_t lo = old_stack_base - 0x100000u;
        if (lo < 0x100000u) lo = 0x100000u;
        uint32_t hi = old_stack_base + USER_STACK_SIZE;
        for (uint32_t va = lo; va < hi; va += 0x1000) {
            uint32_t phys = paging_get_phys(va);
            if (phys) pmm_free_frame(phys & ~0xFFF);
            paging_unmap_in_space(cr3, va);
        }
    }
    cur->user_stack_base = 0;
    cur->brk_base = 0; /* 3G: exec sonrası heap tabanı yeniden ASLR */
    cur->brk_cur = 0;

    // 13A: (zaten doğrulanmış) ELF veya flat içeriği yükle
    if (is_elf) {
        // Her PT_LOAD segmentini yükle
        for (int i = 0; i < eh->e_phnum; i++) {
            struct elf32_phdr* ph = (struct elf32_phdr*)(file_buf + eh->e_phoff + i*eh->e_phentsize);
            if (ph->p_type != PT_LOAD || ph->p_memsz == 0) continue;
            uint32_t vaddr = ph->p_vaddr;
            uint32_t memsz = ph->p_memsz;
            uint32_t filesz = ph->p_filesz;
            uint32_t offset = ph->p_offset;
            uint32_t pages = (memsz + 0xFFF) / 0x1000;
            for (uint32_t p = 0; p < pages; p++) {
                uint32_t va = (vaddr & ~0xFFF) + p*0x1000;
                uint32_t frame = pmm_alloc_frame();
                if (!frame) { kfree(file_buf); return -1; }
                /* 3E W^X: PF_W -> RW+NX, PF_X -> RO+X, diğer -> RO+NX */
                uint32_t mflags = PAGE_USER;
                if (ph->p_flags & 0x2) mflags |= PAGE_RW | PAGE_NX;
                else if (!(ph->p_flags & 0x1)) mflags |= PAGE_NX;
                paging_map_in_space(cr3, va, frame, mflags);
                void* dst = paging_scratch_phys(frame);
                memset(dst, 0, 0x1000);
                uint32_t file_start = offset + p*0x1000;
                uint32_t file_end = offset + filesz;
                if (file_start < file_end) {
                    uint32_t src_off = file_start;
                    uint32_t dst_off = (p==0) ? (vaddr & 0xFFF) : 0;
                    uint32_t chunk = 0x1000 - dst_off;
                    if (src_off + chunk > file_end) chunk = file_end - src_off;
                    if (chunk > 0) memcpy((char*)dst + dst_off, file_buf + src_off, chunk);
                }
            }
            task_add_region(cur, vaddr & ~0xFFF, pages);
        }
        kfree(file_buf);
    } else {
        uint32_t pages = (sz + 0xFFF) / 0x1000;
        if (pages == 0) pages = 1;
        for (uint32_t i = 0; i < pages; i++) {
            uint32_t frame = pmm_alloc_frame();
            if (!frame) { kfree(file_buf); return -1; }
            paging_map_in_space(cr3, USER_CODE_BASE + i*0x1000, frame, PAGE_USER | PAGE_RW);
            void* dst = paging_scratch_phys(frame);
            memset(dst, 0, 0x1000);
            int file_off = i * 0x1000;
            int copy_len = sz - file_off;
            if (copy_len > 0x1000) copy_len = 0x1000;
            if (copy_len < 0) copy_len = 0;
            if (copy_len > 0) memcpy(dst, file_buf + file_off, copy_len);
        }
        kfree(file_buf);
        task_add_region(cur, USER_CODE_BASE, pages);
        entry = USER_CODE_BASE;
    }

    // 3G: Yeni ASLR yığın tabanı (rastgele 4KB hizalı) ve taze sayfalar.
    uint32_t new_stack_base = aslr_stack_base(krand_next());
    cur->user_stack_base = new_stack_base;
    uint32_t stack_pages = USER_STACK_SIZE / 0x1000;
    for (uint32_t i = 0; i < stack_pages; i++) {
        uint32_t frame = pmm_alloc_frame();
        if (!frame) {
            extern void panic_handler(const char*, const char*, int);
            panic_handler("exec: stack icin frame tukendi", __FILE__, __LINE__);
        }
        paging_map_in_space(cr3, new_stack_base + i*0x1000, frame,
                            PAGE_USER | PAGE_RW | PAGE_NX);
        void* dst = paging_scratch_phys(frame);
        memset(dst, 0, 0x1000);
    }
    task_add_region(cur, new_stack_base, stack_pages);
    {
        struct vm_area* sv = (struct vm_area*)kmalloc(sizeof(struct vm_area));
        if (sv) {
            sv->start = new_stack_base;
            sv->end = new_stack_base + USER_STACK_SIZE;
            sv->prot = PROT_READ | PROT_WRITE;
            sv->flags = MAP_PRIVATE | MAP_ANONYMOUS;
            sv->fd = -1;
            sv->next = cur->vmas;
            cur->vmas = sv;
        }
    }

    uint32_t new_esp = new_stack_base + USER_STACK_SIZE;
    /* 19A: argv bloğu — [argc][argv0..][NULL][stringler], esp=argc adresi.
     * Stack sayfaları yukarıda sıfırlandı; en üst sayfaya yazıyoruz. */
    {
        uint32_t total = 4 + (argc19 + 1) * 4 + strneed;
        total = (total + 15) & ~15u; /* 16B hizalı */
        uint32_t base = new_stack_base + USER_STACK_SIZE - total;
        uint32_t* w = (uint32_t*)base;
        /* 3C: SMAP — kullanıcı yığınına argv yazımı AC=1 gerektirir */
        cpu_sec_stac();
        w[0] = (uint32_t)argc19;
        uint32_t* slots = w + 1; /* argv[0..argc-1], sonra NULL */
        char* sp = (char*)(base + 4 + (argc19 + 1) * 4);
        /* argv[0] = path */
        {
            int L = strlen(path) + 1;
            memcpy(sp, path, L);
            slots[0] = (uint32_t)sp;
            sp += (L + 3) & ~3u;
        }
        for (int i = 0; i < ntok; i++) {
            int L = strlen(tok[i]) + 1;
            memcpy(sp, tok[i], L);
            slots[1 + i] = (uint32_t)sp;
            sp += (L + 3) & ~3u;
        }
        slots[argc19] = 0;
        cpu_sec_clac();
        new_esp = base;
    }
    cur->user_eip = entry;
    cur->user_esp = new_esp;
    cur->user_stack_addr = new_esp;
    cur->user_cs = 0x1B;
    cur->user_ss = 0x23;
    cur->user_eflags = 0x202;

    /* 20A: task adını exec edilen programa güncelle (ps çıktısında yansır).
     * fork_child gibi jenerik adlar üzerine path'in son bileşeni gelir. */
    {
        const char* bn = path;
        for (int i = 0; path[i]; i++) if (path[i] == '/') bn = path + i + 1;
        int bnl = 0;
        while (bn[bnl]) bnl++;
        if (bnl > 0 && bnl < TASK_NAME_LEN) {
            for (int i = 0; i < bnl; i++) cur->name[i] = bn[i];
            cur->name[bnl] = 0;
        }
    }

    // Trap frame'i güncelle (syscall'dan dönerken yeni eip/esp'ye gidecek)
    struct registers* regs = syscall_get_regs();
    if (regs) {
        regs->eip = entry;
        regs->useresp = new_esp;
        regs->cs = 0x1B;
        regs->ss = 0x23;
        regs->eflags = 0x202;
        regs->eax = 0; // exec success
    }

    vga_puts("[12C] exec ok "); vga_puts(path); vga_puts(" -> "); vga_puthex(USER_CODE_BASE); vga_puts("\n");
    serial_puts("[12C] exec ok "); serial_puts(path); serial_puts("\n");
    return 0;
}
