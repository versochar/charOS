/* 3D: LSM hook zinciri + genişletilmiş yol politikası host testi (gerçek lsm.c). */
#include <stdio.h>
#include <string.h>
#include <security/lsm.h>

static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) { printf("PASS %s\n", m); pass++; } \
                         else { printf("FAIL %s\n", m); fail++; } } while (0)

static int deny_open_secret(const char* p, int f) { (void)f; return strstr(p, "secret") != 0; }
static int deny_kill_root(int uid, int sig) { (void)sig; return uid == 0; }
static int deny_sys(int nr) { return nr == 42; }
static int hook_path_exec(int op, const char* p) {
    return (op == LSM_OP_EXEC && strstr(p, "/noexec/")) ? 1 : 0;
}

int main(void) {
    lsm_init();
    CHECK(lsm_hook_count() == 0, "init: hook yok");
    CHECK(lsm_file_open("/a/b", 1) == 0, "varsayilan izin");
    CHECK(lsm_deny_prefix("/etc/shadow") == 0, "prefix ekle");
    CHECK(lsm_file_open("/etc/shadow", 1) != 0, "prefix ret");
    CHECK(lsm_file_open("/etc/passwd", 1) == 0, "prefix disi izin");
    CHECK(lsm_deny_prefix("/etc/shadow") == 0, "ayni prefix idempotent");
    lsm_clear_prefixes();
    CHECK(lsm_file_open("/etc/shadow", 1) == 0, "prefix temizlendi");

    /* Kural tablosu: en uzun önek + işlem maskesi */
    CHECK(lsm_add_rule("/skor", LSM_OP_READ, 0) == 0, "rule deny READ /skor");
    CHECK(lsm_check_path("/skor/a", LSM_OP_READ) != 0, "READ ret");
    CHECK(lsm_check_path("/skor/a", LSM_OP_WRITE) == 0, "WRITE etkilenmez");
    CHECK(lsm_file_open("/skor/a", 2) == 0, "O_WRONLY acilis izinli");
    CHECK(lsm_file_open("/skor/a", 1) != 0, "O_RDONLY acilis ret");
    CHECK(lsm_add_rule("/skor/acik", LSM_OP_READ, 1) == 0, "uzun allow prefix");
    CHECK(lsm_check_path("/skor/acik/x", LSM_OP_READ) == 0, "longest prefix allow kazanir");
    CHECK(lsm_check_path("/skor/baska", LSM_OP_READ) != 0, "kisa deny gecerli");
    CHECK(lsm_add_rule("/tie", LSM_OP_READ, 1) == 0, "tie: allow ekle");
    CHECK(lsm_deny_prefix("/tie") == 0, "tie: ayni onek deny gunceller");
    CHECK(lsm_check_path("/tie/x", LSM_OP_READ) != 0, "ayni onekte ret kazanir");

    /* İşlem kapsamı */
    CHECK(lsm_add_rule("/ca", LSM_OP_CREATE, 0) == 0, "CREATE deny");
    CHECK(lsm_file_open("/ca/yeni", 6) != 0, "O_CREAT|O_WRONLY ret");
    CHECK(lsm_file_open("/ca/mevcut", 1) == 0, "READ izinli");
    CHECK(lsm_add_rule("/del", LSM_OP_DELETE, 0) == 0, "DELETE deny");
    CHECK(lsm_check_path("/del/f", LSM_OP_DELETE) != 0, "DELETE ret");
    CHECK(lsm_check_path("/del/f", LSM_OP_WRITE) == 0, "DELETE baska op etkilemez");

    /* Varsayılan ret + allow istisnası */
    lsm_clear_rules();
    lsm_set_default_deny(1);
    CHECK(lsm_check_path("/herhangi", LSM_OP_READ) != 0, "default deny");
    CHECK(lsm_add_rule("/ok", LSM_OP_READ, 1) == 0, "allow istisna");
    CHECK(lsm_check_path("/ok/f", LSM_OP_READ) == 0, "istisna READ izinli");
    CHECK(lsm_check_path("/ok/f", LSM_OP_WRITE) != 0, "istisna disi op default deny");
    lsm_clear_rules();
    CHECK(lsm_check_path("/herhangi", LSM_OP_READ) == 0, "clear sonrasi default allow");
    CHECK(lsm_audit_denies() > 0, "audit deny sayaci artti");

    /* Hook zinciri + path_op */
    struct lsm_hooks h = { "test", deny_open_secret, deny_kill_root, deny_sys, hook_path_exec };
    CHECK(lsm_register(&h) == 0, "hook kaydi");
    CHECK(lsm_hook_count() == 1, "hook sayisi 1");
    CHECK(lsm_file_open("/tmp/secret.txt", 1) != 0, "hook file_open ret");
    CHECK(lsm_file_open("/tmp/ok.txt", 1) == 0, "hook file_open izin");
    CHECK(lsm_task_kill(0, 9) != 0, "hook task_kill ret");
    CHECK(lsm_task_kill(1000, 9) == 0, "hook task_kill izin");
    CHECK(lsm_syscall(42) != 0, "hook syscall ret");
    CHECK(lsm_syscall(1) == 0, "hook syscall izin");
    CHECK(lsm_check_path("/noexec/x", LSM_OP_EXEC) != 0, "hook path_op exec ret");
    CHECK(lsm_check_path("/noexec/x", LSM_OP_READ) == 0, "hook path_op read izin");
    CHECK(lsm_register(&h) != 0, "cift kayit reddedildi");
    /* 3D++: gorev-domeni (etiket) kurallari */
    lsm_clear_rules();
    lsm_set_domain("appA");
    CHECK(lsm_add_rule("/dom", LSM_OP_READ, 0) == 0, "domain: global deny");
    CHECK(lsm_check_path("/dom/x", LSM_OP_READ) != 0, "domain: appA global deny");
    CHECK(lsm_add_task_rule("appA", "/dom", LSM_OP_READ, 1) == 0,
          "domain: appA allow kurali");
    CHECK(lsm_check_path("/dom/x", LSM_OP_READ) == 0,
          "domain: appA ozel allow genel deny'i yener");
    lsm_set_domain("appB");
    CHECK(lsm_check_path("/dom/x", LSM_OP_READ) != 0, "domain: appB hala deny");
    lsm_set_domain("appA");
    lsm_clear_rules();
    lsm_set_default_deny(1);
    CHECK(lsm_add_task_rule("appA", "/only", LSM_OP_READ, 1) == 0,
          "domain: default-deny altinda ozel izin");
    CHECK(lsm_check_path("/only/f", LSM_OP_READ) == 0, "domain: appA izinli");
    lsm_set_domain("appB");
    CHECK(lsm_check_path("/only/f", LSM_OP_READ) != 0, "domain: appB default deny");
    lsm_set_domain("");
    lsm_clear_rules();
    CHECK(lsm_audit_denies() > 0, "domain: audit sayaci");

    /* 3D+++: rol:tip etiketi + joker eslesme */
    lsm_clear_rules();
    lsm_set_domain("system_u:httpd_t");
    CHECK(lsm_add_rule("/www", LSM_OP_READ, 0) == 0, "rt: global deny /www");
    CHECK(lsm_check_path("/www/a", LSM_OP_READ) != 0, "rt: httpd_t global deny");
    CHECK(lsm_add_task_rule("system_u:httpd_t", "/www", LSM_OP_READ, 1) == 0,
          "rt: tam rol:tip allow");
    CHECK(lsm_check_path("/www/a", LSM_OP_READ) == 0, "rt: httpd_t allow");
    lsm_set_domain("system_u:init_t");
    CHECK(lsm_check_path("/www/a", LSM_OP_READ) != 0, "rt: init_t deny");
    CHECK(lsm_add_task_rule("*:httpd_t", "/www/x", LSM_OP_READ, 1) == 0,
          "rt: *:httpd_t joker");
    lsm_set_domain("other_u:httpd_t");
    CHECK(lsm_check_path("/www/x/f", LSM_OP_READ) == 0, "rt: rol jokeri allow");
    CHECK(lsm_check_path("/www/a", LSM_OP_READ) != 0, "rt: global deny diger prefix");
    lsm_set_domain("system_u:httpd_t");
    lsm_clear_rules();
    lsm_set_default_deny(1);
    CHECK(lsm_add_task_rule("system_u:*", "/s", LSM_OP_READ, 1) == 0,
          "rt: rol jokeri kural");
    lsm_set_domain("system_u:any_t");
    CHECK(lsm_check_path("/s/a", LSM_OP_READ) == 0, "rt: system_u:* allow");
    lsm_set_domain("user_u:any_t");
    CHECK(lsm_check_path("/s/a", LSM_OP_READ) != 0, "rt: baska rol deny");
    lsm_set_domain("");
    lsm_clear_rules();

    /* 3D++++: bağlam geçiş tablosu (type/role transition) */
    lsm_clear_rules();
    lsm_clear_transitions();
    lsm_mls_reset();
    lsm_set_domain("system_u:init_t");
    CHECK(lsm_add_transition("system_u:init_t", "/bin/httpd", LSM_OP_EXEC,
                             "system_u:httpd_t") == 0, "trans: kural ekle");
    CHECK(lsm_transition("/bin/other", LSM_OP_EXEC) == 0 &&
          strcmp(lsm_get_domain(), "system_u:init_t") == 0, "trans: eslesmeyen yol degismez");
    CHECK(lsm_transition("/bin/httpd", LSM_OP_READ) == 0 &&
          strcmp(lsm_get_domain(), "system_u:init_t") == 0, "trans: ops uyusmazsa degismez");
    CHECK(lsm_transition("/bin/httpd", LSM_OP_EXEC) == 1 &&
          strcmp(lsm_get_domain(), "system_u:httpd_t") == 0, "trans: rol/tip gecisi");
    CHECK(lsm_transition_count() == 1 &&
          strcmp(lsm_last_transition(), "system_u:httpd_t") == 0, "trans: sayac/son gecis");
    lsm_set_domain("other_u:init_t");
    CHECK(lsm_add_transition("*:init_t", "/usr/svc/", LSM_OP_EXEC, "user_u:svc_t") == 0,
          "trans: joker from kurali");
    CHECK(lsm_transition("/usr/svc/a", LSM_OP_EXEC) == 1 &&
          strcmp(lsm_get_domain(), "user_u:svc_t") == 0, "trans: rol jokeri eslesir");
    lsm_set_domain("system_u:init_t");
    CHECK(lsm_add_transition("*:init_t", "/opt/x", LSM_OP_EXEC, "user_u:wild_t") == 0 &&
          lsm_add_transition("system_u:init_t", "/opt/x", LSM_OP_EXEC, "system_u:exact_t") == 0,
          "trans: ayni onekte joker + tam");
    CHECK(lsm_transition("/opt/x/f", LSM_OP_EXEC) == 1 &&
          strcmp(lsm_get_domain(), "system_u:exact_t") == 0, "trans: tam baglam jokeri yener");
    CHECK(lsm_add_transition("system_u:init_t", "/opt/x", LSM_OP_EXEC, "system_u:exact2_t") == 0,
          "trans: ayni from+prefix gunceller");
    lsm_set_domain("system_u:init_t");
    CHECK(lsm_transition("/opt/x", LSM_OP_EXEC) == 1 &&
          strcmp(lsm_get_domain(), "system_u:exact2_t") == 0, "trans: guncellenmis hedef uygulandi");
    CHECK(lsm_add_transition("", "/a", LSM_OP_EXEC, "t") == -1 &&
          lsm_add_transition("a", "", LSM_OP_EXEC, "t") == -1 &&
          lsm_add_transition("a", "/a", 0, "t") == -1 &&
          lsm_add_transition("a", "/a", LSM_OP_EXEC, "") == -1, "trans: gecersiz argumanlar red");
    lsm_clear_transitions();
    CHECK(lsm_transition_count() == 0 && lsm_last_transition()[0] == '\0', "trans: clear");
    {
        char pfx[8] = "/tA0";
        for (int i = 0; i < LSM_MAX_TRANSITIONS; i++) {
            pfx[2] = (char)('A' + (i / 10));
            pfx[3] = (char)('0' + (i % 10));
            if (lsm_add_transition("a", pfx, LSM_OP_EXEC, "b") != 0) { fail++; break; }
        }
        CHECK(lsm_add_transition("a", "/tZ9", LSM_OP_EXEC, "b") == -1, "trans: 16 dolu -> 17. red");
    }
    lsm_clear_transitions();

    /* 3D++++: MLS seviye + kategori maskesi */
    lsm_mls_reset();
    CHECK(lsm_set_path_mls("/mls/s", 2, 0x3) == 0, "mls: yol etiketi ekle");
    CHECK(lsm_set_path_mls("", 1, 0) == -1 && lsm_set_path_mls("/x", 16, 0) == -1 &&
          lsm_set_path_mls("/x", 0, 0x10000u) == -1, "mls: gecersiz label red");
    lsm_set_domain("");
    lsm_set_mls(1, 0x3);
    CHECK(lsm_mls_check("/mls/s/f", LSM_OP_READ) != 0, "mls: no read-up (1<2)");
    CHECK(lsm_mls_denies() > 0, "mls: deny sayaci");
    CHECK(lsm_check_path("/mls/s/f", LSM_OP_WRITE) == 0, "mls: dusuk seviye yukari yazabilir");
    lsm_set_mls(3, 0x3);
    CHECK(lsm_mls_check("/mls/s/f", LSM_OP_READ) == 0, "mls: yuksek seviye okuyabilir");
    CHECK(lsm_check_path("/mls/s/f", LSM_OP_WRITE) != 0, "mls: no write-down (3>2)");
    lsm_set_mls(2, 0x3);
    CHECK(lsm_check_path("/mls/s/f", LSM_OP_READ) == 0 &&
          lsm_check_path("/mls/s/f", LSM_OP_WRITE) == 0, "mls: esit seviye rw izin");
    lsm_set_mls(2, 0x1);
    CHECK(lsm_mls_check("/mls/s/f", LSM_OP_READ) != 0, "mls: eksik kategori read red");
    lsm_set_mls(2, 0x7);
    CHECK(lsm_check_path("/mls/s/f", LSM_OP_WRITE) != 0, "mls: fazla kategori write red");
    lsm_set_mls(1, 0x3);
    CHECK(lsm_check_path("/mls/s/f", LSM_OP_EXEC) != 0, "mls: EXEC read-up red");
    lsm_set_mls(3, 0x3);
    CHECK(lsm_check_path("/mls/s/f", LSM_OP_EXEC) == 0, "mls: EXEC yuksek seviye izin");
    lsm_set_mls(2, 0x3);
    CHECK(lsm_check_path("/mls/s/f", LSM_OP_READ | LSM_OP_WRITE) == 0,
          "mls: birlesik rw esit izin");
    lsm_set_mls(3, 0x3);
    CHECK(lsm_mls_check("/mls/s/f", LSM_OP_READ | LSM_OP_WRITE) != 0,
          "mls: birlesik rw no write-down red");
    CHECK(lsm_set_path_mls("/mls/s/open", 0, 0) == 0, "mls: uzun onek etiketi");
    lsm_set_mls(2, 0x3);
    CHECK(lsm_check_path("/mls/s/open/f", LSM_OP_READ) == 0, "mls: en uzun onek read izin");
    CHECK(lsm_check_path("/mls/s/open/f", LSM_OP_WRITE) != 0, "mls: en uzun onek write-down red");
    lsm_set_mls(3, 0x3);
    CHECK(lsm_check_path("/unlabeled/x", LSM_OP_READ) == 0 &&
          lsm_check_path("/unlabeled/x", LSM_OP_WRITE) == 0, "mls: etiketsiz yol serbest");
    CHECK(lsm_set_path_mls("/mls/s", 5, 0x1) == 0, "mls: mevcut etiket guncelle");
    lsm_set_mls(4, 0x1);
    CHECK(lsm_mls_check("/mls/s/f", LSM_OP_READ) != 0, "mls: guncel etiket 4<5 read red");
    lsm_set_mls(5, 0x1);
    CHECK(lsm_mls_check("/mls/s/f", LSM_OP_READ) == 0, "mls: guncel etiket esit read izin");
    lsm_mls_reset();
    CHECK(lsm_mls_denies() == 0, "mls: reset deny sayaci");

    /* 3D+++++: MLS range (low..high + kategori araligi) */
    lsm_mls_reset();
    {
        uint32_t olo = LSM_MLS_PACK_LO(1, 3, 0x1);
        uint32_t ohi = LSM_MLS_PACK_HI(0x3);
        CHECK(lsm_set_path_mls_range("/range", olo, ohi) == 0, "mlsr: yol range etiketi");
        CHECK(lsm_set_path_mls_range("/range", LSM_MLS_PACK_LO(3, 1, 0), ohi) == -1,
              "mlsr: low>high red");
        CHECK(lsm_set_path_mls_range("/range", LSM_MLS_PACK_LO(1, 16, 0), ohi) == -1,
              "mlsr: seviye >15 red");
        lsm_set_mls_range(olo, ohi);
        CHECK(lsm_mls_check("/range/f", LSM_OP_READ) == 0 &&
              lsm_check_path("/range/f", LSM_OP_WRITE) == 0 &&
              lsm_check_path("/range/f", LSM_OP_EXEC) == 0, "mlsr: esit aralik rwx");
        /* ust sinir 2 < nesne 3: read-up red, write-up (low<=1, high<=3) izinli */
        lsm_set_mls_range(LSM_MLS_PACK_LO(1, 2, 0x1), LSM_MLS_PACK_HI(0x2));
        CHECK(lsm_mls_check("/range/f", LSM_OP_READ) != 0, "mlsr: high<obj high read red");
        CHECK(lsm_check_path("/range/f", LSM_OP_WRITE) == 0, "mlsr: aralik write-up izin");
        /* eksik kategori read red, write izinli (subset) */
        lsm_set_mls_range(LSM_MLS_PACK_LO(1, 3, 0x0), LSM_MLS_PACK_HI(0x3));
        CHECK(lsm_mls_check("/range/f", LSM_OP_READ) != 0, "mlsr: eksik low kategori read red");
        CHECK(lsm_check_path("/range/f", LSM_OP_WRITE) == 0, "mlsr: kategori subset write izin");
        /* alt sinir 2 > nesne low 1: read izin, write-down red */
        lsm_set_mls_range(LSM_MLS_PACK_LO(2, 3, 0x1), LSM_MLS_PACK_HI(0x3));
        CHECK(lsm_mls_check("/range/f", LSM_OP_READ) == 0, "mlsr: low>=obj low read izin");
        CHECK(lsm_check_path("/range/f", LSM_OP_WRITE) != 0, "mlsr: low>obj low write-down red");
        uint32_t glo = 0, ghi = 0;
        lsm_get_mls_range(&glo, &ghi);
        CHECK(LSM_MLS_LL(glo) == 2 && LSM_MLS_HL(glo) == 3 &&
              LSM_MLS_LC(glo) == 1 && ghi == 3, "mlsr: get round-trip");
        lsm_mls_reset();
    }
    /* SELinux tip zorlama (TE) + yol tip etiketleri */
    {
        lsm_clear_rules(); lsm_clear_transitions(); lsm_mls_reset();
        lsm_clear_te(); lsm_clear_path_types(); lsm_clear_profiles();
        lsm_set_domain("system_u:httpd_t");
        CHECK(lsm_set_path_type("/te", "httpd_content_t") == 0, "te: yol tip etiketi");
        CHECK(lsm_add_te_rule("httpd_t", "httpd_content_t", LSM_OP_READ, 1) == 0,
              "te: read allow kurali");
        CHECK(lsm_check_path("/te/x", LSM_OP_READ) == 0, "te: httpd_t read izinli");
        CHECK(lsm_check_path("/te/x", LSM_OP_WRITE) != 0, "te: kural yok write default deny");
        CHECK(lsm_add_te_rule("httpd_t", "httpd_content_t", LSM_OP_READ | LSM_OP_WRITE, 1) == 0,
              "te: read+write allow guncelle");
        CHECK(lsm_check_path("/te/x", LSM_OP_WRITE) == 0, "te: write izinli");
        CHECK(lsm_add_te_rule("httpd_t", "httpd_content_t", LSM_OP_READ | LSM_OP_WRITE, 0) == 0,
              "te: deny guncelle");
        CHECK(lsm_check_path("/te/x", LSM_OP_READ) != 0 &&
              lsm_check_path("/te/x", LSM_OP_WRITE) != 0, "te: deny read+write");
        lsm_set_domain("system_u:init_t");
        CHECK(lsm_check_path("/te/x", LSM_OP_READ) != 0, "te: baska tip default deny");
        CHECK(lsm_add_te_rule("init_t", "httpd_content_t", LSM_OP_READ, 1) == 0, "te: ikinci tip");
        CHECK(lsm_check_path("/te/x", LSM_OP_READ) == 0, "te: init_t read izinli");
        CHECK(lsm_add_te_rule("", "x", LSM_OP_READ, 1) == -1, "te: bos tip red");
        CHECK(lsm_add_te_rule("a", "b", 0, 1) == -1, "te: bos ops red");
        lsm_clear_te(); lsm_clear_path_types(); lsm_set_domain("");
        CHECK(lsm_check_path("/te/x", LSM_OP_WRITE) == 0, "te: temizlik sonrasi serbest");
    }
    /* AppArmor profil modu: enforce vs complain */
    {
        lsm_clear_rules(); lsm_clear_transitions(); lsm_mls_reset();
        lsm_clear_te(); lsm_clear_path_types(); lsm_clear_profiles();
        lsm_set_domain("appA");
        CHECK(lsm_add_rule("/aa", LSM_OP_READ, 0) == 0, "aa: deny kurali");
        CHECK(lsm_check_path("/aa/f", LSM_OP_READ) != 0, "aa: enforce red");
        CHECK(lsm_set_profile_mode("appA", 1) == 0, "aa: complain modu");
        uint32_t cb = lsm_complain_allows();
        CHECK(lsm_check_path("/aa/f", LSM_OP_READ) == 0, "aa: complain izin verir");
        CHECK(lsm_complain_allows() > cb, "aa: complain sayaci artti");
        CHECK(lsm_profile_complain("appA") == 1, "aa: profil modu okundu");
        lsm_set_profile_mode("appA", 0);
        CHECK(lsm_check_path("/aa/f", LSM_OP_READ) != 0, "aa: enforce geri dondu");
        CHECK(lsm_set_profile_mode("*", 1) == 0, "aa: joker profil");
        lsm_set_domain("appB");
        CHECK(lsm_check_path("/aa/f", LSM_OP_READ) == 0, "aa: joker complain appB");
        lsm_clear_profiles(); lsm_clear_rules(); lsm_set_domain("");
    }

    CHECK(lsm_selftest() == 1, "lsm_selftest PASS");
    CHECK(lsm_hook_count() == 0, "selftest sonrasi temiz");
    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
