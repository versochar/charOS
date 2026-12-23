/* charOS wsh_parse host testi: kabuk sozdizimi, tirnak/kacis, zincir,
 * boru, yonlendirme, arka plan, degisken/glob isaretleri ve hata sinirlari. */
#include <stdio.h>
#include <string.h>
#include "wsh_parse.h"

static int fails = 0;
static int checks = 0;
#define CHECK(c, msg) do { \
    checks++; \
    if (!(c)) { printf("FAIL %s\n", msg); fails++; } \
    else { printf("PASS %s\n", msg); } \
} while (0)

static int parse_ok(const char *s, struct wsh_program *p) {
    memset(p, 0, sizeof(*p));
    int r = wsh_parse(s, p);
    if (r != 0) printf("  parse error %d for: %s\n", r, s);
    return r == 0;
}
static int parse_fail(const char *s) {
    struct wsh_program p;
    memset(&p, 0, sizeof(p));
    int r = wsh_parse(s, &p);
    if (r >= 0) printf("  unexpected success for: %s\n", s);
    return r < 0;
}
static int word_is(const struct wsh_word *w, const char *s) {
    return strcmp(w->text, s) == 0;
}
static int path_is(const struct wsh_path *p, const char *s) {
    return strcmp(p->text, s) == 0;
}

int main(void) {
    struct wsh_program p;

    CHECK(parse_ok("echo hello world", &p), "basit komut parse");
    CHECK(p.npipelines == 1 && p.pipelines[0].nstages == 1 &&
          p.pipelines[0].stages[0].nwords == 3, "basit komut sayilari");
    CHECK(word_is(&p.pipelines[0].stages[0].words[0], "echo") &&
          word_is(&p.pipelines[0].stages[0].words[1], "hello") &&
          word_is(&p.pipelines[0].stages[0].words[2], "world"),
          "basit komut kelimeleri");
    CHECK(p.pipelines[0].background == 0 && p.pipelines[0].cont == WSH_CONT_END,
          "basit komut arka plan/continuation yok");

    CHECK(parse_ok("echo \"a b\" 'c d' e\\ f \"\"", &p), "tirnak ve kacis parse");
    {
        struct wsh_stage *st = &p.pipelines[0].stages[0];
        CHECK(st->nwords == 5, "tirnakli bos kelime dahil 5 kelime");
        CHECK(word_is(&st->words[1], "a b") && word_is(&st->words[2], "c d") &&
              word_is(&st->words[3], "e f") && word_is(&st->words[4], ""),
              "tirnak/kacis cozumlenmesi");
    }

    CHECK(parse_ok("echo hi | cat > /tmp/out", &p), "boru + cikis yonlendirme parse");
    CHECK(p.npipelines == 1 && p.pipelines[0].nstages == 2, "boru 2 asamali");
    CHECK(p.pipelines[0].stages[0].nwords == 2 &&
          p.pipelines[0].stages[1].nwords == 1, "boru asama kelimeleri");
    CHECK(p.pipelines[0].stages[1].has_out &&
          path_is(&p.pipelines[0].stages[1].out_path, "/tmp/out") &&
          p.pipelines[0].stages[1].append == 0, "cikis yonlendirme yolu");

    CHECK(parse_ok("cat < /etc/motd >> /tmp/log", &p), "giris + ekleme yonlendirme parse");
    {
        struct wsh_stage *st = &p.pipelines[0].stages[0];
        CHECK(st->has_in && path_is(&st->in_path, "/etc/motd"), "giris yonlendirme yolu");
        CHECK(st->has_out && st->append == 1 && path_is(&st->out_path, "/tmp/log"),
              "ekleme yonlendirme yolu");
    }

    CHECK(parse_ok("a ; b && c || d", &p), "noktali virgul ve mantiksal zincir parse");
    CHECK(p.npipelines == 4, "zincir 4 pipeline");
    CHECK(p.pipelines[0].cont == WSH_CONT_SEQ && p.pipelines[1].cont == WSH_CONT_AND &&
          p.pipelines[2].cont == WSH_CONT_OR && p.pipelines[3].cont == WSH_CONT_END,
          "continuation turleri");

    CHECK(parse_ok("sleep 100 &", &p), "arka plan & parse");
    CHECK(p.npipelines == 1 && p.pipelines[0].background == 1 &&
          p.pipelines[0].cont == WSH_CONT_END, "arka plan bayragi");
    CHECK(parse_ok("a && b &", &p), "&& ve & birlikte");
    CHECK(p.npipelines == 2 && p.pipelines[0].cont == WSH_CONT_AND &&
          p.pipelines[1].background == 1, "&& sonrasi arka plan");

    CHECK(parse_ok("export FOO=bar; echo $FOO $? 'x$Y' \"z$W\" *.c a?b a\\?b", &p), "degisken/glob isaretleri parse");
    {
        struct wsh_stage *st = &p.pipelines[1].stages[0];
        CHECK(st->nwords == 8, "genisletme ornegi 8 kelime");
        CHECK(word_is(&st->words[1], "$FOO") && (st->words[1].expand_mask & 1ULL),
              "$FOO genisletme isareti");
        CHECK(word_is(&st->words[2], "$?") && (st->words[2].expand_mask & 1ULL),
              "$? genisletme isareti");
        CHECK(word_is(&st->words[3], "x$Y") && st->words[3].expand_mask == 0,
              "tek tirnak icindeki $ genisletilmez");
        CHECK(word_is(&st->words[4], "z$W") && (st->words[4].expand_mask & 2ULL),
              "cift tirnak icindeki $ genisletilir");
        CHECK(word_is(&st->words[5], "*.c") && (st->words[5].glob_mask & 1ULL),
              "yildiz glob isareti");
        CHECK(word_is(&st->words[6], "a?b") && (st->words[6].glob_mask & 2ULL),
              "soru isareti glob isareti");
        CHECK(word_is(&st->words[7], "a?b") && st->words[7].glob_mask == 0,
              "kacisli ? glob isareti degil");
    }

    CHECK(parse_ok("echo \"a|b\" 'c>d' a\\;b a\\&b", &p), "tirnakli operatorler kelime");
    {
        struct wsh_stage *st = &p.pipelines[0].stages[0];
        CHECK(st->nwords == 5 && word_is(&st->words[1], "a|b") &&
              word_is(&st->words[2], "c>d") && word_is(&st->words[3], "a;b") &&
              word_is(&st->words[4], "a&b"), "operatorler kelime icinde literal");
    }

    CHECK(parse_ok("echo hi>out", &p), "bosluksuz cikis yonlendirme");
    CHECK(p.pipelines[0].stages[0].nwords == 2 &&
          p.pipelines[0].stages[0].has_out &&
          path_is(&p.pipelines[0].stages[0].out_path, "out"), "bosluksuz > ayristirma");
    CHECK(parse_ok("echo hi>>out", &p), "bosluksuz ekleme yonlendirme");
    CHECK(p.pipelines[0].stages[0].append == 1 &&
          path_is(&p.pipelines[0].stages[0].out_path, "out"), "bosluksuz >> ayristirma");

    CHECK(parse_ok("", &p) && p.npipelines == 0, "bos satir");
    CHECK(parse_ok("   \t  ", &p) && p.npipelines == 0, "bosluk satiri");

    CHECK(parse_fail("echo \"unterminated"), "kapanmamis cift tirnak hatasi");
    CHECK(parse_fail("echo 'unterminated"), "kapanmamis tek tirnak hatasi");
    CHECK(parse_fail("echo hi |"), "sonda boru hatasi");
    CHECK(parse_fail("a &&"), "sonda && hatasi");
    CHECK(parse_fail("a ||"), "sonda || hatasi");
    CHECK(parse_fail("cat >"), "yonlendirme operand yok");
    CHECK(parse_fail("cat <"), "giris yonlendirme operand yok");
    CHECK(parse_fail("cat > a > b"), "tekrarlanan cikis yonlendirme");
    CHECK(parse_fail("cat < a < b"), "tekrarlanan giris yonlendirme");
    CHECK(parse_fail("a | | b"), "bos boru asamasi");

    CHECK(parse_fail("a;a;a;a;a;a;a;a;a"), "8 pipeline siniri asimi");
    CHECK(parse_fail("a|a|a|a|a|a|a|a|a"), "8 asama siniri asimi");
    CHECK(parse_fail("echo 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16"),
          "16 kelime siniri asimi");
    CHECK(parse_fail("echo 0123456789012345678901234567890123456789012345678901234567890123"),
          "kelime uzunlugu siniri");
    CHECK(parse_fail("echo hi > 01234567890123456789012345678901234567890123456789012345678901234567890123456789"),
          "yol uzunlugu siniri");

    /* komut ikamesi */
    CHECK(parse_ok("echo $(echo x)", &p), "komut ikamesi parse");
    CHECK(p.pipelines[0].stages[0].nwords == 2 &&
          p.subst_count == 1 && strcmp(p.subst_pool[0], "echo x") == 0,
          "komut ikamesi havuzu");
    CHECK((unsigned char)p.pipelines[0].stages[0].words[1].text[0] == 0x01 &&
          (unsigned char)p.pipelines[0].stages[0].words[1].text[1] == 0,
          "komut ikamesi isareti");
    CHECK(p.pipelines[0].stages[0].words[1].expand_mask == 0 &&
          p.pipelines[0].stages[0].words[1].glob_mask == 0,
          "ikame isareti maskelerde isaretli degil");
    CHECK(parse_ok("echo \"$(echo $(date))\"", &p), "ic ice komut ikamesi parse");
    CHECK(p.subst_count == 1 && strcmp(p.subst_pool[0], "echo $(date)") == 0,
          "ic ice ikame havuzda ham kalir");
    CHECK(parse_ok("echo '$(x)' \\$(y)", &p), "tirnakli/kacisli ikame literal");
    CHECK(strcmp(p.pipelines[0].stages[0].words[1].text, "$(x)") == 0 &&
          strcmp(p.pipelines[0].stages[0].words[2].text, "$(y)") == 0,
          "literal ikame metni");
    CHECK(parse_ok("echo \"$(echo \"a b\")\"", &p), "cift tirnak icinde ic ice ikame");
    CHECK(p.subst_count == 1 && strcmp(p.subst_pool[0], "echo \"a b\"") == 0,
          "cift tirnakli ikame havuz metni");
    CHECK(parse_ok("echo \\$\\(x\\)", &p), "kacisli parantezli ikame literal");
    CHECK(p.subst_count == 0 && strcmp(p.pipelines[0].stages[0].words[1].text, "$(x)") == 0,
          "kacisli $(x) literal kelime");
    CHECK(parse_fail("echo $(echo"), "kapanmamis komut ikamesi hata");
    {
        int lit_ok = parse_ok("echo '\x01'", &p) &&
                     p.pipelines[0].stages[0].nwords == 2;
        if (lit_ok) {
            const char *t = p.pipelines[0].stages[0].words[1].text;
            lit_ok = (unsigned char)t[0] == 0x01 &&
                     (unsigned char)t[1] == 0xFF && t[2] == 0;
        }
        CHECK(lit_ok, "literal 0x01 kacisli isaret");
    }
    /* backtick, aritmetik, parametre, alan bolme maskesi */
    CHECK(parse_ok("echo `echo bt`", &p), "backtick komut ikamesi parse");
    CHECK(p.subst_count == 1 && strcmp(p.subst_pool[0], "echo bt") == 0 &&
          (unsigned char)p.pipelines[0].stages[0].words[1].text[0] == 0x01,
          "backtick havuzu ve isareti");
    CHECK(parse_ok("echo \"`echo hi`\"", &p), "cift tirnakta backtick parse");
    CHECK(p.subst_count == 1 && strcmp(p.subst_pool[0], "echo hi") == 0,
          "cift tirnak backtick havuzu");
    CHECK(parse_ok("echo $((1+2*3))", &p), "aritmetik genisletme parse");
    CHECK(p.arith_count == 1 && strcmp(p.arith_pool[0], "1+2*3") == 0 &&
          (unsigned char)p.pipelines[0].stages[0].words[1].text[0] == 0x02,
          "aritmetik havuzu ve isareti");
    CHECK(parse_ok("echo \"$(((1+2)*3))\"", &p), "aritmetik ic parantez parse");
    CHECK(p.arith_count == 1 && strcmp(p.arith_pool[0], "(1+2)*3") == 0,
          "aritmetik ic parantez havuzu");
    CHECK(parse_ok("echo ${X:-def} ${#X}", &p), "parametre genisletme parse");
    CHECK(p.param_count == 2 && strcmp(p.param_pool[0], "X:-def") == 0 &&
          strcmp(p.param_pool[1], "#X") == 0 &&
          (unsigned char)p.pipelines[0].stages[0].words[1].text[0] == 0x03,
          "parametre havuzu ve isareti");
    CHECK(parse_ok("echo $X \"$X\"", &p), "alan bolme maskesi parse");
    {
        struct wsh_stage *st = &p.pipelines[0].stages[0];
        CHECK((st->words[1].split_mask & 1ULL) != 0 &&
              st->words[2].split_mask == 0,
              "tirnaksiz $X split biti, tirnakli degil");
    }
    /* subshell */
    CHECK(parse_ok("(a; b) | c", &p), "subshell + boru parse");
    CHECK(p.pipelines[0].nstages == 2 && p.pipelines[0].stages[0].is_subshell == 1 &&
          strcmp(p.pipelines[0].stages[0].subshell_cmd, "a; b") == 0 &&
          p.pipelines[0].stages[1].nwords == 1,
          "subshell komutu ve sonraki asama");
    CHECK(parse_ok("(cd /; pwd) > /tmp/x", &p), "subshell yonlendirme parse");
    CHECK(p.pipelines[0].stages[0].is_subshell == 1 &&
          p.pipelines[0].stages[0].has_out &&
          strcmp(p.pipelines[0].stages[0].out_path.text, "/tmp/x") == 0,
          "subshell cikis yonlendirmesi");
    CHECK(parse_fail("(a; b"), "kapanmamis subshell hata");
    CHECK(parse_fail("()"), "bos subshell hata");
    CHECK(parse_fail("(echo a) echo b"), "subshell sonrasi fazla kelime hata");
    CHECK(parse_fail("(a) (b)"), "subshell sonrasi ikinci subshell hata");
    /* ** */
    CHECK(parse_ok("echo a/**/b", &p), "cift yildiz parse");
    {
        struct wsh_word *w = &p.pipelines[0].stages[0].words[1];
        CHECK(w->glob_mask == 0x0CULL, "cift yildiz iki glob biti");
    }
    /* sinir: 17 x $(x) ayni kelimede */
    CHECK(parse_fail("echo $(x)$(x)$(x)$(x)$(x)$(x)$(x)$(x)$(x)$(x)$(x)$(x)$(x)$(x)$(x)$(x)$(x)"),
          "16 komut ikamesi siniri");
    CHECK(parse_fail("echo $(aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa)"),
          "tek ikame uzunluk siniri");

    printf("toplam kontrol: %d, hata: %d\n", checks, fails);
    if (fails) return 1;
    printf("SONUC: WSH PARSE TEST PASS\n");
    return 0;
}
