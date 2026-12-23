/* diskfs host testi - gerçek kernel/fs/diskfs.c + RAM-disk blok katmanı.
 * Doğrular: format/mount, yaz/oku, kalıcılık (remount), dizin ağacı,
 * silme kuralları, truncate, stat, fsck (df_check) ve bozulma tespiti. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <fs/diskfs.h>

/* ---- RAM disk (8192 sektör = 4MB) ---- */
#define DISK_SECTORS 8192
static uint8_t ramdisk[DISK_SECTORS * 512];

int blk_present(void) { return 1; }
uint32_t blk_capacity(void) { return DISK_SECTORS; }
int blk_read(uint32_t lba, void* buf) {
    if (lba >= DISK_SECTORS) return -1;
    memcpy(buf, ramdisk + (size_t)lba * 512, 512);
    return 0;
}
int blk_write(uint32_t lba, const void* buf) {
    if (lba >= DISK_SECTORS) return -1;
    memcpy(ramdisk + (size_t)lba * 512, buf, 512);
    return 0;
}

/* ---- NVMe yok ---- */
int nvme_present(void) { return 0; }
int nvme_read_sector(uint64_t lba, void* buf) { (void)lba; (void)buf; return -1; }
int nvme_write_sector(uint64_t lba, const void* buf) { (void)lba; (void)buf; return -1; }
uint64_t nvme_capacity_sectors(void) { return 0; }

/* ---- GPT (yalnızca diskfs_nvme_selftest bağlanır; testte çağrılmaz) ---- */
struct gpt_part;
int gpt_scan_nvme(void) { return -1; }
const struct gpt_part* gpt_cached(int* n) { if (n) *n = 0; return 0; }
int gpt_find_charos(const struct gpt_part* parts, int n) { (void)parts; (void)n; return -1; }

/* ---- çıktı ---- */
void vga_puts(const char* s) { (void)s; }
void vga_putc(char c) { (void)c; }
void vga_putdec(uint32_t v) { (void)v; }
void vga_puthex(uint32_t v) { (void)v; }
void serial_puts(const char* s) { (void)s; }
void serial_puthex(uint32_t v) { (void)v; }

/* ---- test makroları ---- */
static int pass = 0, fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); pass++; } \
    else { printf("FAIL %s\n", msg); fail++; } \
} while (0)

int main(void) {
    memset(ramdisk, 0, sizeof(ramdisk));

    /* 1. Format + mount */
    CHECK(diskfs_format_at(0, DISK_SECTORS) == 0, "format_at");
    CHECK(diskfs_mount_at(0, DISK_SECTORS) == 0, "mount_at");

    /* 2. Dosya yaz/oku */
    const char* d1 = "kalici-veri-123";
    int l1 = strlen(d1);
    CHECK(dfile_write("f1", d1, l1) == l1, "dfile_write f1");
    char rb[64];
    memset(rb, 0, sizeof(rb));
    int n = dfile_read("f1", rb, sizeof(rb));
    CHECK(n == l1 && memcmp(rb, d1, l1) == 0, "dfile_read f1 icerik");

    /* 3. Kalıcılık: yeniden mount (bellekte disk aynı) */
    CHECK(diskfs_mount_at(0, DISK_SECTORS) == 0, "remount");
    memset(rb, 0, sizeof(rb));
    n = dfile_read("f1", rb, sizeof(rb));
    CHECK(n == l1 && memcmp(rb, d1, l1) == 0, "remount sonrasi veri korundu");

    /* 4. Dizin oluştur + altına dosya */
    CHECK(df_mkdir("/dir") == 0, "mkdir /dir");
    CHECK(df_mkdir("/dir") != 0, "ayni dizin tekrar reddedildi");
    CHECK(dfile_write("/dir/f2", "altdosya", 8) == 8, "alt dizine dosya yaz");

    /* 5. Listeleme */
    char lbuf[256];
    int ln = df_readdir("/", lbuf, sizeof(lbuf));
    CHECK(ln > 0 && strstr(lbuf, "f1") && strstr(lbuf, "dir"), "kok listeleme f1+dir");
    ln = df_readdir("/dir", lbuf, sizeof(lbuf));
    CHECK(ln > 0 && strstr(lbuf, "f2"), "alt dizin listeleme f2");

    /* 6. stat */
    struct dfs_stat st;
    CHECK(df_stat("/dir/f2", &st) == 0 && st.size == 8 && st.is_dir == 0, "stat dosya boyut");
    CHECK(df_stat("/dir", &st) == 0 && st.is_dir == 1, "stat dizin");

    /* 7. Silme kuralları */
    CHECK(df_remove("/dir") != 0, "dolu dizin silinemez");
    CHECK(df_remove("/dir/f2") == 0, "alt dosya silindi");
    CHECK(df_remove("/dir") == 0, "bos dizin silindi");

    /* 8. Truncate */
    CHECK(df_truncate("f1") == 0, "truncate f1");
    CHECK(df_stat("f1", &st) == 0 && st.size == 0, "truncate sonrasi boyut 0");

    /* 9. Yol doğrulama */
    CHECK(df_mkdir("/..") != 0, "'..' reddedildi");
    CHECK(df_mkdir("goreli") != 0, "goreli yol reddedildi");
    CHECK(dfile_write("cok_uzun_isim_24_bayti_asan_dosya", "x", 1) != 0, "24+ isim reddedildi");

    /* 10. fsck temiz */
    CHECK(df_check() == 0, "df_check tutarli");

    /* 11. Bozulma tespiti: bitmap'te sahte dolu bit (sahipsiz blok) */
    {
        uint8_t sec[512];
        blk_read(1, sec);            /* bitmap ilk sektör */
        sec[0] ^= 0xFF;             /* rastgele bitleri çevir */
        blk_write(1, sec);
        CHECK(df_check() != 0, "df_check bozulmayi yakaladi");
        sec[0] ^= 0xFF;             /* geri al */
        blk_write(1, sec);
        CHECK(df_check() == 0, "geri alinca tekrar tutarli");
    }

    /* 12. İstatistik */
    struct dfs_stats ds;
    df_stats(&ds);
    CHECK(ds.total_blocks == DISK_SECTORS && ds.inode_count == DISKFS_INODES,
          "df_stats temel alanlar");

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
