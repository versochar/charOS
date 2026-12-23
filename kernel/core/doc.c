/* 29.3: Syscall belge tablosu (nr sıralı, sayı doc_selftest ile denetlenir).
 * Aynı dosya çekirdekte ve host testinde derlenir.
 */
#include "core/doc.h"
#include "core/verify.h"

typedef struct {
    uint32_t nr;
    const char* name;
    const char* desc;
} doc_entry_t;

static const doc_entry_t dtab[] = {
    {0, "EXIT", "cikis kodu ile sonlan"},
    {1, "WRITE", "fd'ye yaz"},
    {2, "READ", "fd'den oku"},
    {3, "GETPID", "pid al"},
    {4, "YIELD", "gorev birak"},
    {5, "GETTICKS", "zaman sayaci"},
    {10, "OPEN", "dosya ac"},
    {11, "CLOSE", "fd kapat"},
    {12, "FORK", "surec cogalt"},
    {13, "PIPE", "boru kur"},
    {14, "SIGNAL", "sinyal yakala"},
    {15, "EXEC", "program yukle"},
    {16, "NANOSLEEP", "kisa uyku"},
    {17, "KILL", "sinyal gonder"},
    {18, "SIGRETURN", "sinyalden don"},
    {19, "WAITPID", "cocuk bekle"},
    {20, "SEM_INIT", "semafor kur"},
    {21, "SEM_WAIT", "semafor bekle"},
    {22, "SEM_POST", "semafor birak"},
    {23, "SEM_DESTROY", "semafor yoket"},
    {24, "NICE", "oncelik ayarla"},
    {90, "MMAP", "bellek esle"},
    {91, "MUNMAP", "eslemeyi kaldir"},
    {130, "CLONE", "iplik klonla"},
    {131, "BLKREAD", "sektor oku"},
    {132, "BLKWRITE", "sektor yaz (RAWIO)"},
    {133, "DFSAVE", "diskfs yaz"},
    {134, "DFLOAD", "diskfs oku"},
    {135, "BLKINFO", "sektor sayisi"},
    {136, "INPUT", "girdi olayi al"},
    {137, "FBINFO", "fb modu al"},
    {138, "BRK", "heap siniri"},
    {139, "FUTEX", "bekle/uyandir"},
    {140, "GETUID", "uid al"},
    {141, "SETUID", "uid ayarla (SETUID)"},
    {142, "GETGID", "gid al"},
    {143, "SETGID", "gid ayarla (SETGID)"},
    {144, "SYSLOG", "halka tampon"},
    {145, "UPTIME", "saniye"},
    {146, "CHMOD", "dosya modu"},
    {147, "DUP2", "fd yonlendir"},
    {148, "TLS_SET", "TLS tabani ata"},
    {149, "TLS_GET", "TLS tabani al"},
    {150, "DFMKDIR", "dizin kur"},
    {151, "DFREMOVE", "sil"},
    {152, "DFTRUNCATE", "sifirla"},
    {153, "DFSTAT", "boyut/tur"},
    {154, "DFLIST", "listele"},
    {155, "DFCHECK", "butunluk"},
    {156, "LSDIR", "chfs listele"},
    {157, "VTSWITCH", "terminal degistir"},
    {158, "TASKLIST", "surec listesi"},
    {159, "GETGROUPS", "gruplari al"},
    {160, "SETGROUPS", "gruplari ata (SETGID)"},
    {161, "CAPGET", "yetki maskesi al"},
    {162, "CAPSET", "yetki kis"},
    {163, "SB_ALLOW", "sandbox serbest"},
    {164, "SB_DENY", "sandbox engelle"},
    {165, "SB_ON", "sandbox ac"},
    {166, "DOCNAME", "syscall adi"},
    {167, "DOCDESC", "syscall aciklamasi"},
    {168, "AUTH", "kimlik dogrula"},
    {169, "CAPAUDIT", "yetki denetim oku"},
    {170, "REBOOT", "yeniden baslat (ADMIN)"},
    {171, "SHUTDOWN", "kapat (ADMIN)"},
    {172, "VOPEN", "VFS dosya ac"},
    {173, "VREAD", "VFS oku"},
    {174, "VWRITE", "VFS yaz"},
    {175, "VCLOSE", "VFS fd kapat"},
    {176, "VMKDIR", "VFS dizin kur"},
    {177, "VUNLINK", "VFS dosya sil"},
    {178, "VRMDIR", "VFS bos dizin sil"},
    {179, "VLIST", "VFS listele"},
    {180, "VSTAT", "VFS stat"},
    {181, "VMOUNT", "VFS mount"},
    {182, "VUMOUNT", "VFS umount"},
    {183, "MNTNS_UNSHARE", "mount namespace ayir"},
    {184, "SOCKET", "soket olustur"},
    {185, "BIND", "soket bagla"},
    {186, "LISTEN", "soket dinle"},
    {187, "ACCEPT", "baglanti kabul et"},
    {188, "CONNECT", "soket baglan"},
    {189, "SEND", "soket gonder"},
    {190, "RECV", "soket al"},
    {191, "MPROTECT", "VMA/sayfa korumasi (W^X)"},
    {192, "SECCOMP_SET", "seccomp BPF-benzeri filtre yukle"},
    {193, "SECCOMP_ON", "seccomp filtresini etkinlestir"},
    {195, "LSM_RULE", "LSM yol kurali ekle (ADMIN)"},
    {196, "LSM_CLEAR", "LSM kurallarini temizle (ADMIN)"},
    {197, "POLL", "soket olaylarini bekle (pollfd dizisi, timeout ms)"},
    {198, "SELECT", "soket okuma/yazma bitmaskelerini bekle (timeout ms)"},
    {199, "FCNTL", "soket fd bayraklari (cmd 0=get 1=set; O_NONBLOCK=0x800)"},
    {200, "SENDTO", "UDP datagram gonder (fd, buf, {len,ip,port})"},
    {201, "RECVFROM", "UDP datagram al + kaynak adres ({len,ip,port})"},
    {202, "SELECT64", "64 fd'ye kadar select ({rlo,rhi,wlo,whi}, nfds, timeout_ms)"},
    {203, "LSM_TASK_RULE", "LSM gorev-domeni kurali (label, prefix, ops|allow<<8) (ADMIN)"},
    {204, "LSM_LABEL", "gorev LSM domain etiketi ayarla (ADMIN)"},
    {205, "LSM_CONTEXT", "gorev rol:tip LSM baglami ayarla (ADMIN)"},
    {206, "SECCOMP_MAP_CREATE", "seccomp stateful map olustur (kind, max_entries) -> id"},
    {207, "SECCOMP_MAP_SET", "seccomp map anahtarina deger yaz (id, key, value)"},
    {208, "SECCOMP_MAP_GET", "seccomp map anahtarini oku (id, key, u32 out)"},
    {209, "LSM_TRANS_RULE", "LSM rol/tip gecis kurali ekle (from, prefix, to) (ADMIN)"},
    {210, "LSM_TRANS_APPLY", "LSM baglam gecisini uygula (path, ops) -> 1/0"},
    {211, "LSM_MLS_SET", "gorev MLS seviye/kategori ayarla (level, cats) (ADMIN)"},
    {212, "LSM_MLS_PATH", "yol MLS seviye/kategori etiketi (prefix, level, cats) (ADMIN)"},
    {213, "SECCOMP_EVENT_GET", "seccomp notify/trace olay kuyrugundan oku (uout=0 count)"},
    {214, "VACL_SET", "VFS POSIX ACL ata/temizle (path, 12B girisler, count) (owner/root)"},
    {215, "VACL_GET", "VFS POSIX ACL oku (path, out, max_entries)"},
    {216, "SECCOMP_SUPERVISOR", "bloklayan seccomp notify/trace modunu ac/kapat (enable) (ADMIN)"},
    {217, "SECCOMP_EVENT_WAIT", "supervisor olay bekle (out28) -> 1 olay / -1"},
    {218, "SECCOMP_EVENT_REPLY", "supervisor olay yanitla (id, action, value)"},
    {219, "SECCOMP_ATTACH", "per-task seccomp supervisor listener ata (tracee pid) (ADMIN)"},
    {220, "SECCOMP_EVENT_CANCEL", "pending/delivered supervisor olayini iptal et (id)"},
    {221, "PTRACE_GETREGS", "bloklu tracee kullanici registerlarini oku (pid, out64)"},
    {222, "PTRACE_SETREGS", "bloklu tracee kullanici registerlarini yaz (pid, in64)"},
    {223, "PTRACE_PEEKDATA", "bloklu tracee belleginden 4B oku (pid, addr, uout)"},
    {224, "PTRACE_POKEDATA", "bloklu tracee bellegine 4B yaz (pid, addr, value)"},
    {225, "PTRACE_SINGLESTEP", "bloklu tracee tek adim (TF/#DB) etkinlestir (pid, enable)"},
    {226, "PTRACE_PEEKUSER", "bloklu tracee kullanici alani ofsetinden 4B oku (pid, off, uout)"},
    {227, "PTRACE_POKEUSER", "bloklu tracee kullanici alani ofsetine 4B yaz (pid, off, value)"},
    {228, "VXATTR_SET", "VFS xattr ata (path, name, u{val,len}) (owner/root)"},
    {229, "VXATTR_GET", "VFS xattr oku (path, name, u{out,max}) -> len"},
    {230, "VXATTR_LIST", "VFS xattr isimlerini listele (path, out, max) NUL ayrik"},
    {231, "VXATTR_REMOVE", "VFS xattr sil (path, name) (owner/root)"},
    {232, "VACL_DEF_SET", "VFS varsayilan ACL ata (path, entries, count) (owner/root)"},
    {233, "VACL_DEF_GET", "VFS varsayilan ACL oku (path, out, max) -> count"},
    {234, "LSM_MLS_RANGE_PATH", "yol MLS range etiketi (prefix, lo, hi) (ADMIN)"},
    {235, "LSM_MLS_RANGE_SET", "gorev MLS range ayarla (lo, hi) (ADMIN)"},
    {236, "LSM_MLS_RANGE_GET", "gorev MLS range oku (out{lo,hi})"},
    {237, "LSM_TE_RULE", "SELinux tip zorlama kurali (subj, obj, ops|allow<<8) (ADMIN)"},
    {238, "LSM_PATH_TYPE", "yol nesne tip etiketi (prefix, type) (ADMIN)"},
    {239, "LSM_PROFILE_MODE", "AppArmor profil modu (label, 0=enforce 1=complain) (ADMIN)"},
};

#define DOC_N (sizeof(dtab) / sizeof(dtab[0]))

/* 29.3: derleme-zamanı kanıtı */
STATIC_ASSERT(DOC_N > 50);

uint32_t doc_count(void) {
    return DOC_N;
}

static const doc_entry_t* doc_find(uint32_t nr) {
    for (uint32_t i = 0; i < DOC_N; i++) {
        if (dtab[i].nr == nr) return &dtab[i];
    }
    return 0;
}

const char* doc_name(uint32_t nr) {
    const doc_entry_t* e = doc_find(nr);
    return e ? e->name : 0;
}

const char* doc_desc(uint32_t nr) {
    const doc_entry_t* e = doc_find(nr);
    return e ? e->desc : 0;
}

int doc_copy(const char* s, char* out, uint32_t max) {
    uint32_t i = 0;
    if (REQUIRE(s != 0 && out != 0 && max > 0, 0xF101) != 0) return -1;
    while (s[i] != '\0') {
        if (REQUIRE(i + 1 < max, 0xF102) != 0) return -1; /* NUL payı */
        out[i] = s[i];
        i++;
    }
    out[i] = '\0';
    return (int)i;
}

int doc_selftest(void) {
    /* sıralılık + boş-ad yok + sayı tutarlılığı */
    for (uint32_t i = 1; i < DOC_N; i++) {
        if (dtab[i].nr <= dtab[i - 1].nr) return -1;
    }
    for (uint32_t i = 0; i < DOC_N; i++) {
        if (!dtab[i].name || !dtab[i].name[0]) return -2;
        if (!dtab[i].desc || !dtab[i].desc[0]) return -3;
    }
    if (doc_count() != DOC_N) return -4;
    if (!doc_name(1) || doc_name(999)) return -5;
    return 0;
}
