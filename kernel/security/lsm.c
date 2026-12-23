/* 3D: Minimal LSM çekirdeği (hook zinciri + genişletilmiş yol politikası). */
#include <security/lsm.h>

static const struct lsm_hooks* hook_tab[LSM_MAX_HOOKS];
static int hook_n;

struct lsm_rule {
    int used;
    char label[LSM_LABEL_LEN]; /* 3D++: bos = genel kural */
    char prefix[LSM_PREFIX_LEN];
    uint32_t ops;
    int allow;
};
static char current_domain[LSM_LABEL_LEN];
static struct lsm_rule rules[LSM_MAX_RULES];
static int default_deny = 0;
static int audit_denies = 0;
/* 3D++++: baglam gecis tablosu */
struct lsm_transition {
    int used;
    char from[LSM_LABEL_LEN];
    char prefix[LSM_PREFIX_LEN];
    char to[LSM_LABEL_LEN];
    uint32_t ops;
};
static struct lsm_transition transitions[LSM_MAX_TRANSITIONS];
static int transition_applied = 0;
static char last_transition[LSM_LABEL_LEN];
/* 3D++++: MLS yol etiketleri + özne seviyesi/kategorileri */
struct lsm_mls_label {
    int used;
    char prefix[LSM_PREFIX_LEN];
    uint32_t low_level, high_level;
    uint32_t low_cats, high_cats;
};
static struct lsm_mls_label mls_labels[LSM_MAX_MLS_LABELS];
static uint32_t cur_mls_low_level = 0, cur_mls_high_level = 0;
static uint32_t cur_mls_low_cats = 0, cur_mls_high_cats = 0;
static uint32_t mls_denies = 0;
static uint32_t mls_complain_allows = 0;
/* 3D+++++: SELinux TE + yol tipleri; AppArmor profil modu */
struct lsm_te_rule {
    int used;
    char stype[LSM_LABEL_LEN];
    char otype[LSM_LABEL_LEN];
    uint32_t ops;
    int allow;
};
static struct lsm_te_rule te_rules[LSM_MAX_TE_RULES];
static int te_active = 0;
struct lsm_path_type {
    int used;
    char prefix[LSM_PREFIX_LEN];
    char type[LSM_LABEL_LEN];
};
static struct lsm_path_type path_types[LSM_MAX_PATH_TYPES];
struct lsm_profile {
    int used;
    char label[LSM_LABEL_LEN];
    int complain;
};
static struct lsm_profile profiles[LSM_MAX_PROFILES];
static uint32_t complain_allows = 0;

static int l_streq(const char* a, const char* b) {
    int i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == b[i];
}
static int l_strlen(const char* s) {
    int n = 0;
    while (s && s[n]) n++;
    return n;
}
static int l_prefix(const char* s, const char* p) {
    if (!s || !p) return 0;
    for (int i = 0; p[i]; i++)
        if (s[i] != p[i]) return 0;
    return 1;
}

void lsm_init(void) {
    for (int i = 0; i < LSM_MAX_HOOKS; i++) hook_tab[i] = 0;
    hook_n = 0;
    for (int i = 0; i < LSM_MAX_RULES; i++) rules[i].used = 0;
    for (int i = 0; i < LSM_MAX_TRANSITIONS; i++) transitions[i].used = 0;
    transition_applied = 0;
    last_transition[0] = '\0';
    for (int i = 0; i < LSM_MAX_MLS_LABELS; i++) mls_labels[i].used = 0;
    cur_mls_low_level = 0; cur_mls_high_level = 0;
    cur_mls_low_cats = 0; cur_mls_high_cats = 0;
    mls_denies = 0; mls_complain_allows = 0;
    for (int i = 0; i < LSM_MAX_TE_RULES; i++) te_rules[i].used = 0;
    te_active = 0;
    for (int i = 0; i < LSM_MAX_PATH_TYPES; i++) path_types[i].used = 0;
    for (int i = 0; i < LSM_MAX_PROFILES; i++) profiles[i].used = 0;
    complain_allows = 0;
    current_domain[0] = '\0';
    default_deny = 0;
    audit_denies = 0;
}

int lsm_register(const struct lsm_hooks* h) {
    if (!h) return -1;
    if (hook_n >= LSM_MAX_HOOKS) return -1;
    for (int i = 0; i < hook_n; i++)
        if (hook_tab[i] == h) return -1;
    hook_tab[hook_n++] = h;
    return 0;
}

void lsm_clear_hooks(void) {
    for (int i = 0; i < LSM_MAX_HOOKS; i++) hook_tab[i] = 0;
    hook_n = 0;
}

int lsm_hook_count(void) { return hook_n; }

static int lsm_add_rule_l(const char* label, const char* prefix,
                          uint32_t ops, int allow) {
    if (!prefix || !prefix[0]) return -1;
    int len = l_strlen(prefix);
    if (len >= LSM_PREFIX_LEN) return -1;
    if ((ops & LSM_OP_ALL) == 0) return -1;
    ops &= LSM_OP_ALL;
    if (!label) label = "";
    int llen = l_strlen(label);
    if (llen >= LSM_LABEL_LEN) return -1;
    for (int i = 0; i < LSM_MAX_RULES; i++) {
        if (rules[i].used && l_streq(rules[i].prefix, prefix) &&
            l_streq(rules[i].label, label)) {
            rules[i].ops = ops;
            rules[i].allow = allow ? 1 : 0;
            return 0;
        }
    }
    for (int i = 0; i < LSM_MAX_RULES; i++) {
        if (!rules[i].used) {
            rules[i].used = 1;
            for (int k = 0; k <= llen; k++) rules[i].label[k] = label[k];
            for (int k = 0; k <= len; k++) rules[i].prefix[k] = prefix[k];
            rules[i].ops = ops;
            rules[i].allow = allow ? 1 : 0;
            return 0;
        }
    }
    return -1;
}

int lsm_add_rule(const char* prefix, uint32_t ops, int allow) {
    return lsm_add_rule_l("", prefix, ops, allow);
}
int lsm_add_task_rule(const char* label, const char* prefix, uint32_t ops, int allow) {
    if (!label || !label[0]) return -1;
    return lsm_add_rule_l(label, prefix, ops, allow);
}
void lsm_set_domain(const char* label) {
    if (!label) label = "";
    int i = 0;
    for (; i < LSM_LABEL_LEN - 1 && label[i]; i++) current_domain[i] = label[i];
    for (; i < LSM_LABEL_LEN; i++) current_domain[i] = '\0';
}
const char* lsm_get_domain(void) { return current_domain; }

void lsm_clear_rules(void) {
    for (int i = 0; i < LSM_MAX_RULES; i++) rules[i].used = 0;
    default_deny = 0;
}

void lsm_set_default_deny(int on) { default_deny = on ? 1 : 0; }
int lsm_audit_denies(void) { return audit_denies; }

void lsm_clear_prefixes(void) {
    /* Geriye uyumluluk: prefix listesi = tüm kurallar; default'a dokunma */
    for (int i = 0; i < LSM_MAX_RULES; i++) rules[i].used = 0;
}

int lsm_deny_prefix(const char* prefix) {
    return lsm_add_rule(prefix, LSM_OP_ALL, 0);
}

/* 3D+++: "rol:tip" domain etiketi / joker (*) eslesmesi.
 * Döner: 0 genel kural, >0 domain spesifiklik (4 tam, 2 tek joker, 1 iki joker),
 *       -1 eslesmez. */
static int lsm_domain_spec(const char* rule_label, const char* cur) {
    if (!rule_label || !rule_label[0]) return 0;
    if (!cur) cur = "";
    int rcolon = -1, ccolon = -1;
    for (int i = 0; rule_label[i]; i++) if (rule_label[i] == ':') { rcolon = i; break; }
    if (rcolon < 0) return l_streq(rule_label, cur) ? 4 : -1;
    for (int i = 0; cur[i]; i++) if (cur[i] == ':') { ccolon = i; break; }
    const char* rrole = rule_label; int rrl = rcolon;
    const char* rtype = rule_label + rcolon + 1; int rtl = l_strlen(rtype);
    const char* crole; int crl;
    const char* ctype; int ctl;
    if (ccolon >= 0) {
        crole = cur; crl = ccolon;
        ctype = cur + ccolon + 1; ctl = l_strlen(ctype);
    } else {
        crole = cur; crl = l_strlen(cur);
        ctype = ""; ctl = 0;
    }
    int role_w = (rrl == 1 && rrole[0] == '*');
    int type_w = (rtl == 1 && rtype[0] == '*');
    int role_ok = role_w || (rrl == crl && l_prefix(crole, rrole) && crl == rrl);
    /* l_prefix crole rrole yönünde; aynı uzunluk kontrolü ile tam eslesme */
    if (!role_w && rrl == crl) {
        role_ok = 1;
        for (int i = 0; i < rrl; i++) if (crole[i] != rrole[i]) { role_ok = 0; break; }
    }
    int type_ok = type_w || (rtl == ctl && ctl == rtl);
    if (type_ok && !type_w) {
        for (int i = 0; i < rtl; i++) if (ctype[i] != rtype[i]) { type_ok = 0; break; }
    }
    if (!role_ok || !type_ok) return -1;
    if (!role_w && !type_w) return 4;
    if (!role_w || !type_w) return 2;
    return 1;
}

/* 3D++++: bağlam geçiş tablosu — from_ctx (jokerli rol:tip) + path prefix + ops -> to_ctx */
int lsm_add_transition(const char* from_ctx, const char* path_prefix,
                       uint32_t ops, const char* to_ctx) {
    if (!from_ctx || !from_ctx[0] || !path_prefix || !path_prefix[0] ||
        !to_ctx || !to_ctx[0]) return -1;
    if (ops == 0 || (ops & ~LSM_OP_ALL) != 0) return -1;
    int fl = l_strlen(from_ctx), pl = l_strlen(path_prefix), tl = l_strlen(to_ctx);
    if (fl >= LSM_LABEL_LEN || pl >= LSM_PREFIX_LEN || tl >= LSM_LABEL_LEN) return -1;
    for (int i = 0; i < LSM_MAX_TRANSITIONS; i++) {
        if (transitions[i].used && l_streq(transitions[i].from, from_ctx) &&
            l_streq(transitions[i].prefix, path_prefix)) {
            transitions[i].ops = ops & LSM_OP_ALL;
            for (int k = 0; k <= tl; k++) transitions[i].to[k] = to_ctx[k];
            return 0;
        }
    }
    for (int i = 0; i < LSM_MAX_TRANSITIONS; i++) {
        if (!transitions[i].used) {
            transitions[i].used = 1;
            for (int k = 0; k <= fl; k++) transitions[i].from[k] = from_ctx[k];
            for (int k = 0; k <= pl; k++) transitions[i].prefix[k] = path_prefix[k];
            for (int k = 0; k <= tl; k++) transitions[i].to[k] = to_ctx[k];
            transitions[i].ops = ops & LSM_OP_ALL;
            return 0;
        }
    }
    return -1;
}
int lsm_transition(const char* path, uint32_t op) {
    if (!path || !path[0] || op == 0) return -1;
    int best_score = -1, best_idx = -1;
    for (int i = 0; i < LSM_MAX_TRANSITIONS; i++) {
        if (!transitions[i].used) continue;
        if ((transitions[i].ops & op) == 0) continue;
        int spec = lsm_domain_spec(transitions[i].from, current_domain);
        if (spec < 0) continue;
        if (!l_prefix(path, transitions[i].prefix)) continue;
        int score = l_strlen(transitions[i].prefix) * 8 + spec;
        if (score > best_score) { best_score = score; best_idx = i; }
    }
    if (best_idx < 0) return 0;
    int tl = l_strlen(transitions[best_idx].to);
    for (int k = 0; k <= tl; k++) current_domain[k] = transitions[best_idx].to[k];
    for (int k = 0; k <= tl; k++) last_transition[k] = transitions[best_idx].to[k];
    transition_applied++;
    return 1;
}
int lsm_transition_count(void) { return transition_applied; }
const char* lsm_last_transition(void) { return last_transition; }
void lsm_clear_transitions(void) {
    for (int i = 0; i < LSM_MAX_TRANSITIONS; i++) transitions[i].used = 0;
    transition_applied = 0;
    last_transition[0] = '\0';
}

/* 3D++++: MLS — özne (level,cats) nesne prefix etiketiyle karşılaştırılır.
 * READ/EXEC: özne nesneyi domine etmeli (level >=, cats superset).
 * WRITE/CREATE/DELETE/MOUNT: nesne özneyi domine etmeli (level <=, cats subset). */
int lsm_set_path_mls_range(const char* prefix, uint32_t lo, uint32_t hi) {
    if (!prefix || !prefix[0]) return -1;
    int pl = l_strlen(prefix);
    if (pl >= LSM_PREFIX_LEN) return -1;
    uint32_t ll = LSM_MLS_LL(lo), hl = LSM_MLS_HL(lo), lc = LSM_MLS_LC(lo);
    uint32_t hc = LSM_MLS_PACK_HI(hi);
    if (ll > LSM_MLS_MAX_LEVEL || hl > LSM_MLS_MAX_LEVEL) return -1;
    if (ll > hl) return -1;
    if ((lc & ~LSM_MLS_MAX_CATS) != 0 || (hc & ~LSM_MLS_MAX_CATS) != 0) return -1;
    if (ll == hl && lc > hc) return -1;
    for (int i = 0; i < LSM_MAX_MLS_LABELS; i++) {
        if (mls_labels[i].used && l_streq(mls_labels[i].prefix, prefix)) {
            mls_labels[i].low_level = ll; mls_labels[i].high_level = hl;
            mls_labels[i].low_cats = lc; mls_labels[i].high_cats = hc;
            return 0;
        }
    }
    for (int i = 0; i < LSM_MAX_MLS_LABELS; i++) {
        if (!mls_labels[i].used) {
            mls_labels[i].used = 1;
            for (int k = 0; k <= pl; k++) mls_labels[i].prefix[k] = prefix[k];
            mls_labels[i].low_level = ll; mls_labels[i].high_level = hl;
            mls_labels[i].low_cats = lc; mls_labels[i].high_cats = hc;
            return 0;
        }
    }
    return -1;
}
int lsm_set_path_mls(const char* prefix, uint32_t level, uint32_t cats) {
    if (level > LSM_MLS_MAX_LEVEL || (cats & ~LSM_MLS_MAX_CATS) != 0) return -1;
    return lsm_set_path_mls_range(prefix, LSM_MLS_PACK_LO(level, level, cats),
                                  LSM_MLS_PACK_HI(cats));
}
void lsm_set_mls_range(uint32_t lo, uint32_t hi) {
    uint32_t ll = LSM_MLS_LL(lo), hl = LSM_MLS_HL(lo), lc = LSM_MLS_LC(lo);
    uint32_t hc = LSM_MLS_PACK_HI(hi);
    if (ll > LSM_MLS_MAX_LEVEL) ll = LSM_MLS_MAX_LEVEL;
    if (hl > LSM_MLS_MAX_LEVEL) hl = LSM_MLS_MAX_LEVEL;
    if (ll > hl) ll = hl;
    cur_mls_low_level = ll; cur_mls_high_level = hl;
    cur_mls_low_cats = lc & LSM_MLS_MAX_CATS;
    cur_mls_high_cats = hc & LSM_MLS_MAX_CATS;
}
void lsm_set_mls(uint32_t level, uint32_t cats) {
    if (level > LSM_MLS_MAX_LEVEL) level = LSM_MLS_MAX_LEVEL;
    lsm_set_mls_range(LSM_MLS_PACK_LO(level, level, cats), LSM_MLS_PACK_HI(cats));
}
void lsm_get_mls(uint32_t* level, uint32_t* cats) {
    if (level) *level = cur_mls_high_level;
    if (cats) *cats = cur_mls_high_cats;
}
void lsm_get_mls_range(uint32_t* lo, uint32_t* hi) {
    if (lo) *lo = LSM_MLS_PACK_LO(cur_mls_low_level, cur_mls_high_level, cur_mls_low_cats);
    if (hi) *hi = LSM_MLS_PACK_HI(cur_mls_high_cats);
}
uint32_t lsm_mls_denies(void) { return mls_denies; }
uint32_t lsm_mls_complain_allows(void) { return mls_complain_allows; }
void lsm_mls_reset(void) {
    for (int i = 0; i < LSM_MAX_MLS_LABELS; i++) mls_labels[i].used = 0;
    cur_mls_low_level = 0; cur_mls_high_level = 0;
    cur_mls_low_cats = 0; cur_mls_high_cats = 0;
    mls_denies = 0; mls_complain_allows = 0;
}
/* MLS range karsilastirma: READ/EXEC icin ozne seviye/kategori araligi
 * nesneyi domine etmeli (low>=low, high>=high, cats superset);
 * WRITE/CREATE/DELETE/MOUNT icin nesne ozneyi domine etmeli (write-up). */
static int mls_allows(const char* path, uint32_t ops) {
    if (!path) return 0;
    int best_len = -1, best = -1;
    for (int i = 0; i < LSM_MAX_MLS_LABELS; i++) {
        if (!mls_labels[i].used) continue;
        if (!l_prefix(path, mls_labels[i].prefix)) continue;
        int pl = l_strlen(mls_labels[i].prefix);
        if (pl > best_len) { best_len = pl; best = i; }
    }
    if (best < 0) return 1;
    uint32_t oll = mls_labels[best].low_level, ohl = mls_labels[best].high_level;
    uint32_t olc = mls_labels[best].low_cats, ohc = mls_labels[best].high_cats;
    if (ops & (LSM_OP_READ | LSM_OP_EXEC)) {
        if (cur_mls_low_level < oll || cur_mls_high_level < ohl) return 0;
        if ((cur_mls_low_cats & olc) != olc || (cur_mls_high_cats & ohc) != ohc) return 0;
    }
    if (ops & (LSM_OP_WRITE | LSM_OP_CREATE | LSM_OP_DELETE | LSM_OP_MOUNT)) {
        if (cur_mls_low_level > oll || cur_mls_high_level > ohl) return 0;
        if ((cur_mls_low_cats & ~olc) != 0 || (cur_mls_high_cats & ~ohc) != 0) return 0;
    }
    return 1;
}
/* SELinux TE: ozne tipi (domain'in ':' sonrasi) -> yol tip etiketi. */
static const char* lsm_subject_type(void) {
    const char* p = current_domain;
    for (int i = 0; current_domain[i]; i++) if (current_domain[i] == ':') p = current_domain + i + 1;
    return p;
}
static const char* lsm_obj_type(const char* path) {
    int best_len = -1, best = -1;
    for (int i = 0; i < LSM_MAX_PATH_TYPES; i++) {
        if (!path_types[i].used) continue;
        if (!l_prefix(path, path_types[i].prefix)) continue;
        int pl = l_strlen(path_types[i].prefix);
        if (pl > best_len) { best_len = pl; best = i; }
    }
    return best >= 0 ? path_types[best].type : 0;
}
static int lsm_te_allows(const char* path, uint32_t ops) {
    if (!te_active) return 1;
    const char* otype = lsm_obj_type(path);
    if (!otype || !otype[0]) return 1; /* etiketsiz nesne: TE kisiti yok */
    const char* stype = lsm_subject_type();
    int matched = 0, allow = 0;
    for (int i = 0; i < LSM_MAX_TE_RULES; i++) {
        if (!te_rules[i].used) continue;
        if (!(te_rules[i].ops & ops)) continue;
        if (!l_streq(te_rules[i].stype, stype)) continue;
        if (!l_streq(te_rules[i].otype, otype)) continue;
        matched = 1;
        if (!te_rules[i].allow) return 0;
        allow = 1;
    }
    return matched ? allow : 0;
}
int lsm_add_te_rule(const char* subj_type, const char* obj_type, uint32_t ops, int allow) {
    if (!subj_type || !subj_type[0] || !obj_type || !obj_type[0]) return -1;
    if (ops == 0 || (ops & ~LSM_OP_ALL) != 0) return -1;
    int sl = l_strlen(subj_type), ol = l_strlen(obj_type);
    if (sl >= LSM_LABEL_LEN || ol >= LSM_LABEL_LEN) return -1;
    for (int i = 0; i < LSM_MAX_TE_RULES; i++) {
        if (te_rules[i].used && l_streq(te_rules[i].stype, subj_type) &&
            l_streq(te_rules[i].otype, obj_type)) {
            te_rules[i].ops = ops & LSM_OP_ALL;
            te_rules[i].allow = allow ? 1 : 0;
            te_active = 1; return 0;
        }
    }
    for (int i = 0; i < LSM_MAX_TE_RULES; i++) {
        if (!te_rules[i].used) {
            te_rules[i].used = 1;
            for (int k = 0; k <= sl; k++) te_rules[i].stype[k] = subj_type[k];
            for (int k = 0; k <= ol; k++) te_rules[i].otype[k] = obj_type[k];
            te_rules[i].ops = ops & LSM_OP_ALL;
            te_rules[i].allow = allow ? 1 : 0;
            te_active = 1; return 0;
        }
    }
    return -1;
}
int lsm_set_path_type(const char* prefix, const char* type) {
    if (!prefix || !prefix[0] || !type || !type[0]) return -1;
    int pl = l_strlen(prefix), tl = l_strlen(type);
    if (pl >= LSM_PREFIX_LEN || tl >= LSM_LABEL_LEN) return -1;
    for (int i = 0; i < LSM_MAX_PATH_TYPES; i++) {
        if (path_types[i].used && l_streq(path_types[i].prefix, prefix)) {
            for (int k = 0; k <= tl; k++) path_types[i].type[k] = type[k];
            return 0;
        }
    }
    for (int i = 0; i < LSM_MAX_PATH_TYPES; i++) {
        if (!path_types[i].used) {
            path_types[i].used = 1;
            for (int k = 0; k <= pl; k++) path_types[i].prefix[k] = prefix[k];
            for (int k = 0; k <= tl; k++) path_types[i].type[k] = type[k];
            return 0;
        }
    }
    return -1;
}
void lsm_clear_te(void) {
    for (int i = 0; i < LSM_MAX_TE_RULES; i++) te_rules[i].used = 0;
    te_active = 0;
}
void lsm_clear_path_types(void) {
    for (int i = 0; i < LSM_MAX_PATH_TYPES; i++) path_types[i].used = 0;
}
int lsm_set_profile_mode(const char* label, int complain) {
    if (!label || !label[0]) return -1;
    int ll = l_strlen(label);
    if (ll >= LSM_LABEL_LEN) return -1;
    for (int i = 0; i < LSM_MAX_PROFILES; i++) {
        if (profiles[i].used && l_streq(profiles[i].label, label)) {
            profiles[i].complain = complain ? 1 : 0; return 0;
        }
    }
    for (int i = 0; i < LSM_MAX_PROFILES; i++) {
        if (!profiles[i].used) {
            profiles[i].used = 1;
            for (int k = 0; k <= ll; k++) profiles[i].label[k] = label[k];
            profiles[i].complain = complain ? 1 : 0; return 0;
        }
    }
    return -1;
}
int lsm_profile_complain(const char* label) {
    if (!label) return 0;
    for (int i = 0; i < LSM_MAX_PROFILES; i++)
        if (profiles[i].used && l_streq(profiles[i].label, label)) return profiles[i].complain;
    for (int i = 0; i < LSM_MAX_PROFILES; i++)
        if (profiles[i].used && l_streq(profiles[i].label, "*")) return profiles[i].complain;
    return 0;
}
void lsm_clear_profiles(void) {
    for (int i = 0; i < LSM_MAX_PROFILES; i++) profiles[i].used = 0;
    complain_allows = 0;
}
uint32_t lsm_complain_allows(void) { return complain_allows; }

int lsm_mls_check(const char* path, uint32_t ops) {
    if (!path) return -1;
    if (!mls_allows(path, ops & LSM_OP_ALL)) { mls_denies++; return -1; }
    return 0;
}

/* Yol kuralı değerlendirmesi + path_op hook zinciri. */
int lsm_check_path(const char* path, uint32_t ops) {
    if (!path) return -1;
    ops &= LSM_OP_ALL;
    int best_score = -1, best_allow = 1, found = 0;
    for (int i = 0; i < LSM_MAX_RULES; i++) {
        if (!rules[i].used) continue;
        if (!(rules[i].ops & ops)) continue;
        int spec = lsm_domain_spec(rules[i].label, current_domain);
        if (spec < 0) continue;
        if (!l_prefix(path, rules[i].prefix)) continue;
        int score = l_strlen(rules[i].prefix) * 8 + spec;
        if (score > best_score) {
            best_score = score; best_allow = rules[i].allow; found = 1;
        } else if (score == best_score && !rules[i].allow) {
            best_allow = 0;
        }
    }
    int allow;
    if (found) allow = best_allow;
    else allow = default_deny ? 0 : 1;
    if (!allow && lsm_profile_complain(current_domain)) {
        allow = 1; complain_allows++;
    }
    if (allow) {
        if (!lsm_te_allows(path, ops)) { allow = 0; audit_denies++; }
        else if (!mls_allows(path, ops)) {
            if (lsm_profile_complain(current_domain)) { mls_complain_allows++; complain_allows++; }
            else { allow = 0; mls_denies++; }
        } else for (int i = 0; i < hook_n; i++) {
            const struct lsm_hooks* h = hook_tab[i];
            if (h->path_op && h->path_op((int)ops, path) != 0) { allow = 0; break; }
        }
    }
    if (!allow) audit_denies++;
    return allow ? 0 : -1;
}

/* Açma bayraklarından işlem maskesi (chfs ve VFS bayrakları aynı: 1/2/3/4/8/16) */
static uint32_t open_ops(int flags) {
    int acc = flags & 3;
    uint32_t ops = 0;
    if (acc == 0 || acc == 1) ops |= LSM_OP_READ;
    else if (acc == 2) ops |= LSM_OP_WRITE;
    else ops |= LSM_OP_READ | LSM_OP_WRITE;
    if (flags & 4) ops |= LSM_OP_CREATE;
    if (flags & 8) ops |= LSM_OP_WRITE;
    return ops;
}

int lsm_file_open(const char* path, int flags) {
    if (!path) return -1;
    if (lsm_check_path(path, open_ops(flags)) != 0) return -1;
    for (int i = 0; i < hook_n; i++) {
        const struct lsm_hooks* h = hook_tab[i];
        if (h->file_open && h->file_open(path, flags) != 0) {
            audit_denies++;
            return -1;
        }
    }
    return 0;
}

int lsm_task_kill(int target_uid, int sig) {
    for (int i = 0; i < hook_n; i++) {
        const struct lsm_hooks* h = hook_tab[i];
        if (h->task_kill && h->task_kill(target_uid, sig) != 0) return -1;
    }
    return 0;
}

int lsm_syscall(int nr) {
    if (nr < 0) return -1;
    for (int i = 0; i < hook_n; i++) {
        const struct lsm_hooks* h = hook_tab[i];
        if (h->syscall && h->syscall(nr) != 0) return -1;
    }
    return 0;
}

/* ---- boot selftesti ---- */
static int sel_deny_syscall(int nr) { return nr == 999; }
static int sel_kill_hook(int uid, int sig) { (void)sig; return uid == 42; }
static int sel_path_hook(int op, const char* path) {
    return (op == LSM_OP_EXEC && l_prefix(path, "/blocked")) ? 1 : 0;
}

int lsm_selftest(void) {
    lsm_init();
    int ok = 1;
    if (lsm_file_open("/tmp/x", 1) != 0) ok = 0;
    if (lsm_deny_prefix("/secret/") != 0) ok = 0;
    if (lsm_file_open("/secret/key", 1) == 0) ok = 0;
    if (lsm_file_open("/public", 1) != 0) ok = 0;
    /* uzun önek allow, kısa deny'ı yener */
    if (lsm_add_rule("/secret/ok", LSM_OP_READ | LSM_OP_WRITE, 1) != 0) ok = 0;
    if (lsm_check_path("/secret/ok/x", LSM_OP_READ) != 0) ok = 0;
    if (lsm_check_path("/secret/ok/x", LSM_OP_WRITE) != 0) ok = 0;
    /* işlem maskesi: yalnız WRITE deny */
    if (lsm_add_rule("/data", LSM_OP_WRITE, 0) != 0) ok = 0;
    if (lsm_check_path("/data/f", LSM_OP_READ) != 0) ok = 0;
    if (lsm_check_path("/data/f", LSM_OP_WRITE) == 0) ok = 0;
    if (lsm_add_rule("/data/open", LSM_OP_READ | LSM_OP_WRITE, 0) != 0) ok = 0;
    if (lsm_deny_prefix("/data/open") != 0) ok = 0; /* aynı önek günceller */
    if (lsm_check_path("/data/open/f", LSM_OP_READ) == 0) ok = 0;
    /* default deny + allow istisnası */
    lsm_clear_rules();
    if (lsm_file_open("/secret/key", 1) != 0) ok = 0;      /* kural kalktı */
    lsm_set_default_deny(1);
    if (lsm_check_path("/anything", LSM_OP_READ) == 0) ok = 0;
    if (lsm_add_rule("/allowed", LSM_OP_READ, 1) != 0) ok = 0;
    if (lsm_check_path("/allowed/f", LSM_OP_READ) != 0) ok = 0;
    if (lsm_check_path("/allowed/f", LSM_OP_WRITE) == 0) ok = 0;
    lsm_clear_rules();
    if (lsm_audit_denies() == 0) ok = 0;
    struct lsm_hooks h = { "sel", 0, sel_kill_hook, sel_deny_syscall, sel_path_hook };
    if (lsm_register(&h) != 0) ok = 0;
    if (lsm_hook_count() != 1) ok = 0;
    if (lsm_syscall(999) == 0) ok = 0;
    if (lsm_syscall(1) != 0) ok = 0;
    if (lsm_task_kill(42, 9) == 0) ok = 0;
    if (lsm_task_kill(7, 9) != 0) ok = 0;
    if (lsm_check_path("/blocked/x", LSM_OP_EXEC) == 0) ok = 0;
    if (lsm_check_path("/ok/x", LSM_OP_EXEC) != 0) ok = 0;
    if (lsm_register(&h) == 0) ok = 0;                      /* çift kayıt ret */
    lsm_clear_hooks();
    if (lsm_syscall(999) != 0) ok = 0;
    lsm_init();
    return ok;
}
