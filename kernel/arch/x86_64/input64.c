/* M1D: 64-bit girdi alt sistemi — ortak olay kuyrugu + PS/2 fare/klavye.
 * USB HID klavye raporlari kernel64.c'deki xHCI/EHCI poll'undan
 * input64_hid_report() ile bu kuyruga beslenir. */
#include "arch/x86_64/longmode.h"

#define INPUT64_Q 128u
static struct k64_input_event in_q[INPUT64_Q];
static volatile u32 in_head = 0, in_tail = 0;

static int in_mouse_present = 0;
static int in_kbd_present = 0;

static inline u8 inb_p(u16 port) {
    u8 r; __asm__ volatile("inb %1, %0" : "=a"(r) : "Nd"(port)); return r;
}
static inline void outb_p(u16 port, u8 v) {
    __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port));
}
static inline u64 in_flags(void) {
    u64 f; __asm__ volatile("pushfq; popq %0" : "=r"(f)); return f;
}
static inline void in_cli(void) { __asm__ volatile("cli" ::: "memory"); }
static inline void in_restore(u64 f) { if (f & 0x200ULL) __asm__ volatile("sti" ::: "memory"); }
static inline void in_pause(void) { __asm__ volatile("pause"); }

int input64_push(u32 type, u32 code, int x, int y) {
    u64 f = in_flags();
    in_cli();
    u32 h = in_head, t = in_tail;
    if (h - t >= INPUT64_Q) { in_restore(f); return 0; }
    struct k64_input_event *e = &in_q[h & (INPUT64_Q - 1u)];
    e->type = type; e->code = code; e->x = x; e->y = y;
    __atomic_store_n(&in_head, h + 1u, __ATOMIC_RELEASE);
    in_restore(f);
    return 1;
}

int input64_pop(struct k64_input_event *out) {
    u32 t = __atomic_load_n(&in_tail, __ATOMIC_RELAXED);
    u32 h = __atomic_load_n(&in_head, __ATOMIC_ACQUIRE);
    if (t == h) return 0;
    if (out) *out = in_q[t & (INPUT64_Q - 1u)];
    __atomic_store_n(&in_tail, t + 1u, __ATOMIC_RELEASE);
    return 1;
}

void input64_clear_queue(void) {
    u64 f = in_flags();
    in_cli();
    __atomic_store_n(&in_head, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&in_tail, 0u, __ATOMIC_RELEASE);
    in_restore(f);
}

/* --- PS/2 klavye: set-1 scancode -> ASCII --- */
static const char in_sc_map[128] = {
    0, 27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n', 0,
    'a','s','d','f','g','h','j','k','l',';','\'','`', 0,
    '\\','z','x','c','v','b','n','m',',','.','/', 0,
    '*', 0, ' ', 0, 0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
};
static const char in_sc_shift[128] = {
    0, 27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n', 0,
    'A','S','D','F','G','H','J','K','L',':','"','~', 0,
    '|','Z','X','C','V','B','N','M','<','>','?', 0,
    '*', 0, ' ', 0, 0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
    0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0
};
static int in_shift = 0, in_ctrl = 0, in_alt = 0, in_ext = 0, in_caps = 0, in_super = 0;
static int in_altgr = 0, in_layout_tr = 0;
static unsigned char in_key_ascii[128];

#define IN_TR_GG   0x80u
#define IN_TR_GGU  0x81u
#define IN_TR_UU   0x82u
#define IN_TR_UUU  0x83u
#define IN_TR_DOT  0x84u
#define IN_TR_DOTU 0x85u
#define IN_TR_SH   0x86u
#define IN_TR_SHU  0x87u
#define IN_TR_OE   0x88u
#define IN_TR_OEU  0x89u
#define IN_TR_CE   0x8Au
#define IN_TR_CEU  0x8Bu
#define IN_TR_NONE 0xFFFFFFFFu

void input64_set_layout(int tr) { in_layout_tr = tr ? 1 : 0; }

static u32 in_tr_key(u8 key, int shift, int altgr) {
    if (altgr) {
        switch (key) {
        case 0x10: return '@';
        case 0x11: return '?';
        case 0x04: return '#';
        case 0x05: return '$';
        case 0x07: return '{';
        case 0x08: return '[';
        case 0x09: return ']';
        case 0x0A: return '}';
        case 0x0B: return '\\';
        case 0x0C: return '|';
        case 0x0D: return '?';
        case 0x33: return ',';
        case 0x34: return ';';
        case 0x35: return ':';
        case 0x1A: return '~';
        case 0x1B: return '_';
        case 0x2B: return '`';
        default: break;
        }
    }
    if (shift) {
        switch (key) {
        case 0x02: return '!'; case 0x03: return '\''; case 0x04: return '^';
        case 0x05: return '+'; case 0x06: return '%'; case 0x07: return '&';
        case 0x08: return '/'; case 0x09: return '('; case 0x0A: return ')';
        case 0x0B: return '='; case 0x0C: return '?'; case 0x0D: return '_';
        case 0x10: return 'Q'; case 0x11: return 'W'; case 0x12: return 'E';
        case 0x13: return 'R'; case 0x14: return 'T'; case 0x15: return 'Y';
        case 0x16: return 'U'; case 0x17: return 'I'; case 0x18: return 'O';
        case 0x19: return 'P'; case 0x1A: return IN_TR_GGU;
        case 0x1B: return IN_TR_UUU;
        case 0x1E: return 'A'; case 0x1F: return 'S'; case 0x20: return 'D';
        case 0x21: return 'F'; case 0x22: return 'G'; case 0x23: return 'H';
        case 0x24: return 'J'; case 0x25: return 'K'; case 0x26: return 'L';
        case 0x27: return IN_TR_SHU; case 0x28: return IN_TR_DOTU;
        case 0x29: return '~'; case 0x2B: return '>';
        case 0x2C: return 'Z'; case 0x2D: return 'X'; case 0x2E: return 'C';
        case 0x2F: return 'V'; case 0x30: return 'B'; case 0x31: return 'N';
        case 0x32: return 'M'; case 0x33: return IN_TR_OEU;
        case 0x34: return IN_TR_CEU; case 0x35: return ':';
        default: return IN_TR_NONE;
        }
    }
    switch (key) {
    case 0x02: return '1'; case 0x03: return '2'; case 0x04: return '3';
    case 0x05: return '4'; case 0x06: return '5'; case 0x07: return '6';
    case 0x08: return '7'; case 0x09: return '8'; case 0x0A: return '9';
    case 0x0B: return '0'; case 0x0C: return '*'; case 0x0D: return '-';
    case 0x10: return 'q'; case 0x11: return 'w'; case 0x12: return 'e';
    case 0x13: return 'r'; case 0x14: return 't'; case 0x15: return 'y';
    case 0x16: return 'u'; case 0x17: return IN_TR_DOT; case 0x18: return 'o';
    case 0x19: return 'p'; case 0x1A: return IN_TR_GG; case 0x1B: return IN_TR_UU;
    case 0x1E: return 'a'; case 0x1F: return 's'; case 0x20: return 'd';
    case 0x21: return 'f'; case 0x22: return 'g'; case 0x23: return 'h';
    case 0x24: return 'j'; case 0x25: return 'k'; case 0x26: return 'l';
    case 0x27: return IN_TR_SH; case 0x28: return 'i'; case 0x29: return '"';
    case 0x2B: return '<'; case 0x2C: return 'z'; case 0x2D: return 'x';
    case 0x2E: return 'c'; case 0x2F: return 'v'; case 0x30: return 'b';
    case 0x31: return 'n'; case 0x32: return 'm'; case 0x33: return IN_TR_OE;
    case 0x34: return IN_TR_CE; case 0x35: return '.';
    default: return IN_TR_NONE;
    }
}

static int in_key_mods(void) {
    return (in_shift ? 1 : 0) | (in_ctrl ? 2 : 0) | (in_alt ? 4 : 0) |
           (in_caps ? 8 : 0) | (in_super ? 16 : 0) | (in_altgr ? 32 : 0);
}
void input64_keyboard_scancode(u8 sc) {
    if (sc == 0xE0) { in_ext = 1; return; }
    if (in_ext) {
        in_ext = 0;
        u8 released = (u8)(sc & 0x80u);
        u8 key = (u8)(sc & 0x7Fu);
        if (key == 0x5B || key == 0x5C) { in_super = !released; return; }
        if (key == 0x1D) { in_ctrl = !released; return; }
        if (key == 0x38) { in_altgr = !released; return; }
        u32 code = 0;
        switch (key) {
        case 0x4B: code = K64_KEY_LEFT; break;
        case 0x4D: code = K64_KEY_RIGHT; break;
        case 0x48: code = K64_KEY_UP; break;
        case 0x50: code = K64_KEY_DOWN; break;
        case 0x47: code = K64_KEY_HOME; break;
        case 0x4F: code = K64_KEY_END; break;
        case 0x49: code = K64_KEY_PGUP; break;
        case 0x51: code = K64_KEY_PGDN; break;
        case 0x53: code = K64_KEY_DELETE; break;
        default: break;
        }
        if (code) {
            if (released) (void)input64_push(K64_INPUT_KEY_RELEASE, code, in_key_mods(), 0);
            else (void)input64_push(K64_INPUT_KEY_PRESS, code, in_key_mods(), 0);
        }
        return;
    }
    u8 released = (u8)(sc & 0x80u);
    u8 key = (u8)(sc & 0x7Fu);
    if (key >= 128) return;
    if (key == 0x2A || key == 0x36) { in_shift = !released; return; }
    if (key == 0x1D) { in_ctrl = !released; return; }
    if (key == 0x38) { in_alt = !released; return; }
    if (key == 0x3A && !released) { in_caps = !in_caps; return; }
    if (released) {
        unsigned char c = in_key_ascii[key];
        in_key_ascii[key] = 0;
        if (c) (void)input64_push(K64_INPUT_KEY_RELEASE, (u32)c, in_key_mods(), 0);
        return;
    }
    u32 c = 0;
    if (in_layout_tr) {
        int shifted = (in_shift ^ in_caps) ? 1 : 0;
        u32 tc = in_tr_key(key, shifted, in_altgr);
        if (tc != IN_TR_NONE) c = tc;
    }
    if (!c) {
        if (in_sc_map[key] >= 'a' && in_sc_map[key] <= 'z') {
            int shifted = in_shift ^ in_caps;
            c = (u32)(u8)(shifted ? in_sc_shift[key] : in_sc_map[key]);
        } else {
            c = (u32)(u8)(in_shift ? in_sc_shift[key] : in_sc_map[key]);
        }
    }
    if (c) {
        in_key_ascii[key] = (unsigned char)c;
        (void)input64_push(K64_INPUT_KEY_PRESS, c, in_key_mods(), 0);
    }
    (void)in_ctrl; (void)in_alt;
}
/* --- PS/2 fare: 3 baytlik paket --- */
static u8 in_mouse_pkt[3];
static int in_mouse_idx = 0;
static u8 in_mouse_prev_btn = 0;

void input64_mouse_byte(u8 b) {
    if (in_mouse_idx == 0 && !(b & 0x08u)) return;
    in_mouse_pkt[in_mouse_idx++] = b;
    if (in_mouse_idx < 3) return;
    in_mouse_idx = 0;
    u8 b0 = in_mouse_pkt[0], b1 = in_mouse_pkt[1], b2 = in_mouse_pkt[2];
    if (b0 & 0xC0u) return; /* X/Y overflow: paketi at */
    u8 btn = (u8)(b0 & 0x07u);
    int dx = (b0 & 0x10u) ? (int)(signed char)b1 : (int)b1;
    int dy_raw = (b0 & 0x20u) ? (int)(signed char)b2 : (int)b2;
    int dy = -dy_raw; /* PS/2 yukari-artar -> ekran asagi-artar */
    if (dx || dy)
        (void)input64_push(K64_INPUT_POINTER_MOVE, btn, dx, dy);
    if (btn != in_mouse_prev_btn)
        (void)input64_push(K64_INPUT_POINTER_BTN, btn, in_key_mods(), 0);
    in_mouse_prev_btn = btn;
}

/* --- USB HID boot klavye raporu -> olaylar --- */
static u8 in_hid_prev[6];
static u8 in_hid_mods = 0;
static u8 in_hid_usage_sc1(u8 usage);

static u32 in_hid_ascii(u8 usage, u8 mods) {
    int shift = (mods & 0x22u) != 0; /* sol/sag shift */
    if (in_layout_tr) {
        u8 sc1 = in_hid_usage_sc1(usage);
        if (sc1) {
            u32 tc = in_tr_key(sc1, shift, (mods & 0x40u) != 0);
            if (tc != IN_TR_NONE) return tc;
        }
    }
    if (usage >= 0x04u && usage <= 0x1Du) {
        char c = (char)('a' + (usage - 0x04u));
        return (u32)(u8)(shift ? (char)(c - 32) : c);
    }
    if (usage >= 0x1Eu && usage <= 0x27u) {
        static const char digits[] = "1234567890";
        static const char syms[] = "!@#$%^&*()";
        int i = (int)(usage - 0x1Eu);
        return (u32)(u8)(shift ? syms[i] : digits[i]);
    }
    switch (usage) {
    case 0x28: return '\n';
    case 0x29: return 27;
    case 0x2A: return '\b';
    case 0x2B: return '\t';
    case 0x2C: return ' ';
    case 0x2D: return (u32)(u8)(shift ? '_' : '-');
    case 0x2E: return (u32)(u8)(shift ? '+' : '=');
    case 0x2F: return (u32)(u8)(shift ? '{' : '[');
    case 0x30: return (u32)(u8)(shift ? '}' : ']');
    case 0x31: return (u32)(u8)(shift ? '|' : '\\');
    case 0x33: return (u32)(u8)(shift ? ':' : ';');
    case 0x34: return (u32)(u8)(shift ? '"' : '\'');
    case 0x35: return (u32)(u8)(shift ? '~' : '`');
    case 0x36: return (u32)(u8)(shift ? '<' : ',');
    case 0x37: return (u32)(u8)(shift ? '>' : '.');
    case 0x38: return (u32)(u8)(shift ? '?' : '/');
    case 0x4F: return K64_KEY_RIGHT;
    case 0x50: return K64_KEY_LEFT;
    case 0x51: return K64_KEY_DOWN;
    case 0x52: return K64_KEY_UP;
    case 0x4A: return K64_KEY_HOME;
    case 0x4D: return K64_KEY_END;
    case 0x4B: return K64_KEY_PGUP;
    case 0x4E: return K64_KEY_PGDN;
    case 0x4C: return K64_KEY_DELETE;
    default: return 0;
    }
}

static u32 in_hid_mods_bits(u8 mods) {
    return ((mods & 0x22u) ? 1u : 0u) | ((mods & 0x11u) ? 2u : 0u) |
           ((mods & 0x04u) ? 4u : 0u) | ((mods & 0x88u) ? 16u : 0u) |
           ((mods & 0x40u) ? 32u : 0u);
}
static u8 in_hid_usage_sc1(u8 usage) {
    static const u8 letters[26] = {
        0x1E,0x30,0x2E,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,0x32,
        0x31,0x18,0x19,0x10,0x13,0x1F,0x14,0x16,0x2F,0x11,0x2D,0x15,0x2C
    };
    if (usage >= 0x04u && usage <= 0x1Du) return letters[usage - 0x04u];
    if (usage >= 0x1Eu && usage <= 0x27u) return (u8)(0x02u + (usage - 0x1Eu));
    switch (usage) {
    case 0x2D: return 0x0C; case 0x2E: return 0x0D;
    case 0x2F: return 0x1A; case 0x30: return 0x1B; case 0x31: return 0x2B;
    case 0x33: return 0x27; case 0x34: return 0x28; case 0x35: return 0x29;
    case 0x36: return 0x33; case 0x37: return 0x34; case 0x38: return 0x35;
    default: return 0;
    }
}

/* --- USB HID boot fare raporu -> pointer olaylari --- */
static u8 in_hid_mouse_prev = 0;
void input64_hid_mouse_report(u8 buttons, int dx, int dy) {
    u8 btn = (u8)(buttons & 0x07u);
    if (dx || dy)
        (void)input64_push(K64_INPUT_POINTER_MOVE, btn, dx, dy);
    if (btn != in_hid_mouse_prev) {
        int mods = in_key_mods() | (int)in_hid_mods_bits(in_hid_mods);
        (void)input64_push(K64_INPUT_POINTER_BTN, btn, mods, 0);
        in_hid_mouse_prev = btn;
    }
}

void input64_hid_report(const u8 *keys, int count, u8 mods) {
    if (count < 0) count = 0;
    if (count > 6) count = 6;
    u8 nw[6] = {0,0,0,0,0,0};
    if (keys) for (int i = 0; i < count; i++) nw[i] = keys[i];
    for (int i = 0; i < 6; i++) {
        u8 k = in_hid_prev[i];
        if (!k) continue;
        int still = 0;
        for (int j = 0; j < 6; j++) if (nw[j] == k) { still = 1; break; }
        if (!still) {
            u32 c = in_hid_ascii(k, in_hid_mods);
            if (c) (void)input64_push(K64_INPUT_KEY_RELEASE, c,
                                      (int)in_hid_mods_bits(in_hid_mods), 0);
        }
    }
    for (int i = 0; i < 6; i++) {
        u8 k = nw[i];
        if (!k) continue;
        int was = 0;
        for (int j = 0; j < 6; j++) if (in_hid_prev[j] == k) { was = 1; break; }
        if (!was) {
            u32 c = in_hid_ascii(k, mods);
            if (c) (void)input64_push(K64_INPUT_KEY_PRESS, c,
                                      (int)in_hid_mods_bits(mods), 0);
        }
    }
    for (int i = 0; i < 6; i++) in_hid_prev[i] = nw[i];
    in_hid_mods = mods;
}

/* --- i8042 PS/2 init (32-bit mouse.c mantiginin 64-bit uyarlamasi) --- */
#define I8042_DATA 0x60
#define I8042_STAT 0x64
#define I8042_CMD  0x64
#define I8042_WAIT 200000

static int i8042_wait_in(void) {
    for (int i = 0; i < I8042_WAIT; i++) {
        if (!(inb_p(I8042_STAT) & 0x02u)) return 1;
        if ((i & 0xFFF) == 0) in_pause();
    }
    return 0;
}
static int i8042_wait_out(void) {
    for (int i = 0; i < I8042_WAIT; i++) {
        if (inb_p(I8042_STAT) & 0x01u) return 1;
        if ((i & 0xFFF) == 0) in_pause();
    }
    return 0;
}
static void i8042_flush(void) {
    for (int i = 0; i < 64; i++) {
        if (!(inb_p(I8042_STAT) & 0x01u)) break;
        (void)inb_p(I8042_DATA);
    }
}
static int i8042_write_cmd(u8 cmd) {
    if (!i8042_wait_in()) return 0;
    outb_p(I8042_CMD, cmd);
    return 1;
}
static int i8042_aux_write(u8 b) {
    if (!i8042_write_cmd(0xD4)) return 0;
    if (!i8042_wait_in()) return 0;
    outb_p(I8042_DATA, b);
    return 1;
}
static int i8042_aux_read(u8 *out) {
    for (int i = 0; i < I8042_WAIT; i++) {
        u8 st = inb_p(I8042_STAT);
        if (st & 0x01u) {
            u8 b = inb_p(I8042_DATA);
            if (st & 0x20u) { if (out) *out = b; return 1; }
        } else if ((i & 0xFFF) == 0) in_pause();
    }
    return 0;
}
static int ps2_cmd_ack(u8 cmd) {
    for (int t = 0; t < 3; t++) {
        if (!i8042_aux_write(cmd)) return 0;
        u8 r = 0;
        if (!i8042_aux_read(&r)) return 0;
        if (r == 0xFA) return 1;
        if (r != 0xFE) return 0;
    }
    return 0;
}
static int ps2_cmd_data(u8 cmd, u8 data) {
    if (!ps2_cmd_ack(cmd)) return 0;
    if (!i8042_aux_write(data)) return 0;
    u8 r = 0;
    if (!i8042_aux_read(&r)) return 0;
    return r == 0xFA;
}

static int ps2_mouse_init(void) {
    in_mouse_present = 0;
    u64 flags = in_flags();
    in_cli();
    if (inb_p(I8042_STAT) == 0xFFu) { in_restore(flags); return 0; }
    (void)i8042_write_cmd(0xAD); /* keyboard kapa */
    (void)i8042_write_cmd(0xA7); /* aux kapa */
    i8042_flush();
    int ok = 1;
    if (!i8042_write_cmd(0xA8)) ok = 0;
    u8 cfg = 0;
    if (ok) {
        if (!i8042_write_cmd(0x20) || !i8042_wait_out()) ok = 0;
        else cfg = inb_p(I8042_DATA);
    }
    if (ok) {
        cfg |= 0x03u; /* keyboard IRQ + AUX IRQ */
        if (!i8042_write_cmd(0x60) || !i8042_wait_in()) ok = 0;
        else outb_p(I8042_DATA, cfg);
    }
    (void)i8042_write_cmd(0xAE); /* keyboard tekrar acik */
    if (ok) {
        if (!i8042_aux_write(0xFF)) ok = 0; /* fare reset */
        if (ok) {
            u8 r = 0;
            if (!i8042_aux_read(&r) || r != 0xFA) ok = 0;
            else if (!i8042_aux_read(&r) || r != 0xAA) ok = 0;
            else if (!i8042_aux_read(&r)) ok = 0; /* device id */
        }
    }
    if (ok && !ps2_cmd_ack(0xF6)) ok = 0;         /* defaults */
    if (ok && !ps2_cmd_data(0xF3, 100)) ok = 0;   /* sample rate */
    if (ok && !ps2_cmd_data(0xE8, 2)) ok = 0;     /* resolution */
    if (ok && !ps2_cmd_ack(0xE6)) ok = 0;         /* scaling 1:1 */
    if (ok && !ps2_cmd_ack(0xF4)) ok = 0;         /* reporting on */
    (void)i8042_write_cmd(0xAE);
    in_restore(flags);
    in_mouse_present = ok ? 1 : 0;
    return in_mouse_present;
}

int input64_init(void) {
    input64_clear_queue();
    in_shift = in_ctrl = in_alt = in_ext = in_caps = in_super = 0;
    in_altgr = 0;
    for (int i = 0; i < 128; i++) in_key_ascii[i] = 0;
    in_mouse_idx = 0; in_mouse_prev_btn = 0;
    for (int i = 0; i < 6; i++) in_hid_prev[i] = 0;
    in_hid_mods = 0;
    in_hid_mouse_prev = 0;
    in_kbd_present = (inb_p(I8042_STAT) != 0xFFu) ? 1 : 0;
    (void)ps2_mouse_init();
    return 0;
}

int input64_mouse_present(void) { return in_mouse_present; }
int input64_keyboard_present(void) { return in_kbd_present; }
