/* 3F: seccomp-BPF benzeri program yorumlayıcısı (saf, host testli). */
#include <process/seccomp.h>
#include <core/verify.h>

STATIC_ASSERT(sizeof(struct seccomp_insn) == 8);

static int valid_code(uint16_t c) {
    switch (c) {
    case SECCOMP_LD_NR:
    case SECCOMP_LD_ARG0:
    case SECCOMP_LD_ARG1:
    case SECCOMP_LD_ARG2:
    case SECCOMP_JMP_EQ:
    case SECCOMP_JMP_NE:
    case SECCOMP_JMP_GT:
    case SECCOMP_JMP_GE:
    case SECCOMP_JMP_SET:
    case SECCOMP_RET:
    case SECCOMP_LD_ABS:
    case SECCOMP_LDX_IMM:
    case SECCOMP_LD_IND:
    case SECCOMP_ST:
    case SECCOMP_STX:
    case SECCOMP_LD_MEM:
    case SECCOMP_LDX_MEM:
    case SECCOMP_ALU_AND:
    case SECCOMP_ALU_OR:
    case SECCOMP_ALU_ADD:
    case SECCOMP_JMP_LT:
    case SECCOMP_JMP_LE:
    case SECCOMP_JA:
    case SECCOMP_END:
    case SECCOMP_LD_IMM:
    case SECCOMP_ALU_SUB:
    case SECCOMP_ALU_XOR:
    case SECCOMP_ALU_MUL:
    case SECCOMP_ALU_LSH:
    case SECCOMP_ALU_RSH:
    case SECCOMP_ALU_NEG:
    case SECCOMP_ALU_DIV:
    case SECCOMP_ALU_MOD:
    case SECCOMP_ALU_ARSH:
    case SECCOMP_MAP_LOOKUP:
    case SECCOMP_MAP_UPDATE:
    case SECCOMP_MAP_DELETE:
    case SECCOMP_MAP_ERASE:
        return 1;
    default:
        return 0;
    }
}

int seccomp_validate(const struct seccomp_insn* prog, int len) {
    if (!prog || len <= 0 || len > SECCOMP_MAX_INSNS) return -1;
    for (int i = 0; i < len; i++) {
        uint16_t c = prog[i].code;
        if (!valid_code(c)) return -1;
        if ((c == SECCOMP_ALU_DIV || c == SECCOMP_ALU_MOD) && prog[i].k == 0)
            return -1;
        if (c == SECCOMP_LD_ABS) {
            if ((prog[i].k & 3u) != 0 || prog[i].k + 4u > sizeof(struct seccomp_data))
                return -1;
        }
        if (c == SECCOMP_ST || c == SECCOMP_STX ||
            c == SECCOMP_LD_MEM || c == SECCOMP_LDX_MEM) {
            if (prog[i].k >= SECCOMP_SCRATCH_WORDS) return -1;
        }
        if (c == SECCOMP_MAP_LOOKUP || c == SECCOMP_MAP_UPDATE ||
            c == SECCOMP_MAP_DELETE || c == SECCOMP_MAP_ERASE) {
            if (prog[i].k >= SECCOMP_MAX_MAPS) return -1;
        }
        if (c == SECCOMP_RET || c == SECCOMP_END) {
            if (prog[i].k > SECCOMP_ACT_TRACE) return -1;
        } else if (c == SECCOMP_JA) {
            int64_t off = (int64_t)(int32_t)prog[i].k;
            int64_t tgt = (int64_t)i + 1 + off;
            if (tgt < 0 || tgt >= (int64_t)len) return -1;
            if (c == SECCOMP_ALU_DIV && prog[i].k == 0) return -1;
        } else if (c == SECCOMP_JMP_EQ || c == SECCOMP_JMP_NE ||
                   c == SECCOMP_JMP_GT || c == SECCOMP_JMP_GE ||
                   c == SECCOMP_JMP_SET || c == SECCOMP_JMP_LT ||
                   c == SECCOMP_JMP_LE) {
            uint32_t t1 = (uint32_t)i + 1 + prog[i].jt;
            uint32_t t2 = (uint32_t)i + 1 + prog[i].jf;
            if ((int)t1 >= len || (int)t2 >= len) return -1;
        }
    }
    /* Son talimat RET/END olmalı (fall-through güvenli sonlanır) */
    if (prog[len - 1].code != SECCOMP_RET && prog[len - 1].code != SECCOMP_END)
        return -1;
    return 0;
}

/* 3F+++: stateful map deposu */
struct seccomp_map_entry {
    uint32_t used;
    uint32_t key;
    uint32_t value;
};
struct seccomp_map {
    int used;
    uint32_t kind;
    uint32_t max_entries;
    uint32_t count;
    struct seccomp_map_entry entries[SECCOMP_MAP_MAX_ENTRIES];
};
static struct seccomp_map seccomp_maps[SECCOMP_MAX_MAPS];

void seccomp_maps_reset(void) {
    for (int i = 0; i < SECCOMP_MAX_MAPS; i++) {
        seccomp_maps[i].used = 0;
        seccomp_maps[i].kind = 0;
        seccomp_maps[i].max_entries = 0;
        seccomp_maps[i].count = 0;
        for (int j = 0; j < SECCOMP_MAP_MAX_ENTRIES; j++) {
            seccomp_maps[i].entries[j].used = 0;
            seccomp_maps[i].entries[j].key = 0;
            seccomp_maps[i].entries[j].value = 0;
        }
    }
}
int seccomp_map_create(uint32_t kind, uint32_t max_entries) {
    if (kind > SECCOMP_MAP_HASH) return -1;
    if (max_entries == 0 || max_entries > SECCOMP_MAP_MAX_ENTRIES) return -1;
    for (int i = 0; i < SECCOMP_MAX_MAPS; i++) {
        if (!seccomp_maps[i].used) {
            seccomp_maps[i].used = 1;
            seccomp_maps[i].kind = kind;
            seccomp_maps[i].max_entries = max_entries;
            seccomp_maps[i].count = 0;
            for (int j = 0; j < SECCOMP_MAP_MAX_ENTRIES; j++) {
                seccomp_maps[i].entries[j].used = 0;
                seccomp_maps[i].entries[j].key = 0;
                seccomp_maps[i].entries[j].value = 0;
            }
            return i;
        }
    }
    return -1;
}
static struct seccomp_map* map_by_id(int id) {
    if (id < 0 || id >= SECCOMP_MAX_MAPS) return 0;
    if (!seccomp_maps[id].used) return 0;
    return &seccomp_maps[id];
}
static int map_key_valid(const struct seccomp_map* m, uint32_t key) {
    if (m->kind == SECCOMP_MAP_ARRAY) return key < m->max_entries;
    return 1;
}
int seccomp_map_lookup(int id, uint32_t key, uint32_t* out) {
    struct seccomp_map* m = map_by_id(id);
    if (!m || !out) return -1;
    if (!map_key_valid(m, key)) return -1;
    for (uint32_t i = 0; i < SECCOMP_MAP_MAX_ENTRIES; i++) {
        if (m->entries[i].used && m->entries[i].key == key) {
            *out = m->entries[i].value;
            return 0;
        }
    }
    return 1;
}
int seccomp_map_update(int id, uint32_t key, uint32_t value) {
    struct seccomp_map* m = map_by_id(id);
    if (!m) return -1;
    if (!map_key_valid(m, key)) return -1;
    for (uint32_t i = 0; i < SECCOMP_MAP_MAX_ENTRIES; i++) {
        if (m->entries[i].used && m->entries[i].key == key) {
            m->entries[i].value = value;
            return 0;
        }
    }
    if (m->count >= m->max_entries) return -1;
    for (uint32_t i = 0; i < SECCOMP_MAP_MAX_ENTRIES; i++) {
        if (!m->entries[i].used) {
            m->entries[i].used = 1;
            m->entries[i].key = key;
            m->entries[i].value = value;
            m->count++;
            return 0;
        }
    }
    return -1;
}
int seccomp_map_delete(int id, uint32_t key) {
    struct seccomp_map* m = map_by_id(id);
    if (!m) return -1;
    if (!map_key_valid(m, key)) return -1;
    for (uint32_t i = 0; i < SECCOMP_MAP_MAX_ENTRIES; i++) {
        if (m->entries[i].used && m->entries[i].key == key) {
            m->entries[i].used = 0;
            m->entries[i].key = 0;
            m->entries[i].value = 0;
            if (m->count) m->count--;
            return 0;
        }
    }
    return 0;
}
int seccomp_map_erase(int id) {
    struct seccomp_map* m = map_by_id(id);
    if (!m) return -1;
    for (uint32_t i = 0; i < SECCOMP_MAP_MAX_ENTRIES; i++) {
        m->entries[i].used = 0;
        m->entries[i].key = 0;
        m->entries[i].value = 0;
    }
    m->count = 0;
    return 0;
}
int seccomp_map_count(int id) {
    struct seccomp_map* m = map_by_id(id);
    return m ? (int)m->count : -1;
}
int seccomp_map_kind(int id) {
    struct seccomp_map* m = map_by_id(id);
    return m ? (int)m->kind : -1;
}
int seccomp_map_max_entries(int id) {
    struct seccomp_map* m = map_by_id(id);
    return m ? (int)m->max_entries : -1;
}

/* 3F++++: user-notify / trace olay kuyrugu */
static struct seccomp_event seccomp_evq[SECCOMP_MAX_EVENTS];
static uint32_t seccomp_ev_head, seccomp_ev_tail, seccomp_ev_count;
void seccomp_events_reset(void) {
    seccomp_ev_head = 0; seccomp_ev_tail = 0; seccomp_ev_count = 0;
    for (int i = 0; i < SECCOMP_MAX_EVENTS; i++) {
        seccomp_evq[i].kind = 0; seccomp_evq[i].nr = 0;
        seccomp_evq[i].args[0] = seccomp_evq[i].args[1] = seccomp_evq[i].args[2] = 0;
        seccomp_evq[i].pid = 0;
    }
}
int seccomp_event_count(void) { return (int)seccomp_ev_count; }
int seccomp_event_record(uint32_t kind, uint32_t nr, const uint32_t args[3], uint32_t pid) {
    if (kind > 1u) return -1;
    if (seccomp_ev_count >= SECCOMP_MAX_EVENTS) return -1;
    struct seccomp_event* e = &seccomp_evq[seccomp_ev_tail];
    e->kind = kind;
    e->nr = nr;
    e->args[0] = args ? args[0] : 0;
    e->args[1] = args ? args[1] : 0;
    e->args[2] = args ? args[2] : 0;
    e->pid = pid;
    seccomp_ev_tail = (seccomp_ev_tail + 1u) % SECCOMP_MAX_EVENTS;
    seccomp_ev_count++;
    return 0;
}
int seccomp_event_pop(struct seccomp_event* out) {
    if (!out || seccomp_ev_count == 0) return 0;
    *out = seccomp_evq[seccomp_ev_head];
    seccomp_ev_head = (seccomp_ev_head + 1u) % SECCOMP_MAX_EVENTS;
    seccomp_ev_count--;
    return 1;
}

/* 3F+++++: bloklayan supervisor kuyrugu (state: 1=pending, 2=delivered,
 * 3=replied; id==0 serbest). Erisim cagiran katmanda task_lock ile korunur. */
struct seccomp_super_slot {
    uint32_t id;
    uint32_t state;
    uint32_t listener;
    struct seccomp_super_event ev;
    int32_t action;
    int32_t value;
};
static struct seccomp_super_slot seccomp_sq[SECCOMP_SUPER_MAX];
static uint32_t seccomp_super_next_id = 1;
static uint32_t seccomp_super_blocking = 0;

void seccomp_super_reset(void) {
    for (int i = 0; i < SECCOMP_SUPER_MAX; i++) {
        seccomp_sq[i].id = 0;
        seccomp_sq[i].state = 0;
        seccomp_sq[i].listener = 0;
        seccomp_sq[i].ev.id = 0;
        seccomp_sq[i].ev.kind = 0;
        seccomp_sq[i].ev.nr = 0;
        seccomp_sq[i].ev.args[0] = seccomp_sq[i].ev.args[1] = seccomp_sq[i].ev.args[2] = 0;
        seccomp_sq[i].ev.pid = 0;
        seccomp_sq[i].action = 0;
        seccomp_sq[i].value = 0;
    }
    seccomp_super_next_id = 1;
    seccomp_super_blocking = 0;
}
void seccomp_super_set_mode(int on) { seccomp_super_blocking = on ? 1u : 0u; }
int seccomp_super_mode(void) { return (int)seccomp_super_blocking; }

static struct seccomp_super_slot* super_find_id(uint32_t id) {
    if (!id) return 0;
    for (int i = 0; i < SECCOMP_SUPER_MAX; i++)
        if (seccomp_sq[i].id == id) return &seccomp_sq[i];
    return 0;
}

int seccomp_super_record_for(uint32_t kind, uint32_t nr, const uint32_t args[3],
                             uint32_t pid, uint32_t listener, uint32_t* out_id) {
    if (kind > 1u || !out_id) return -1;
    int slot = -1;
    for (int i = 0; i < SECCOMP_SUPER_MAX; i++)
        if (seccomp_sq[i].id == 0) { slot = i; break; }
    if (slot < 0) return -1;
    uint32_t id = seccomp_super_next_id++;
    if (id == 0) id = seccomp_super_next_id++;
    struct seccomp_super_slot* s = &seccomp_sq[slot];
    s->id = id;
    s->state = 1;
    s->listener = listener;
    s->action = 0;
    s->value = 0;
    s->ev.id = id;
    s->ev.kind = kind;
    s->ev.nr = nr;
    s->ev.args[0] = args ? args[0] : 0;
    s->ev.args[1] = args ? args[1] : 0;
    s->ev.args[2] = args ? args[2] : 0;
    s->ev.pid = pid;
    *out_id = id;
    return 0;
}
int seccomp_super_record(uint32_t kind, uint32_t nr, const uint32_t args[3],
                         uint32_t pid, uint32_t* out_id) {
    return seccomp_super_record_for(kind, nr, args, pid, 0, out_id);
}

int seccomp_super_next_for(uint32_t listener_pid, struct seccomp_super_event* out) {
    if (!out) return -1;
    int best = -1;
    uint32_t best_id = 0;
    for (int i = 0; i < SECCOMP_SUPER_MAX; i++) {
        if (seccomp_sq[i].id == 0 || seccomp_sq[i].state != 1) continue;
        if (seccomp_sq[i].listener != 0 && seccomp_sq[i].listener != listener_pid) continue;
        if (best < 0 || (int32_t)(seccomp_sq[i].id - best_id) < 0) {
            best = i; best_id = seccomp_sq[i].id;
        }
    }
    if (best < 0) return 0;
    seccomp_sq[best].state = 2;
    *out = seccomp_sq[best].ev;
    return 1;
}
int seccomp_super_next(struct seccomp_super_event* out) {
    if (!out) return -1;
    int best = -1;
    uint32_t best_id = 0;
    for (int i = 0; i < SECCOMP_SUPER_MAX; i++) {
        if (seccomp_sq[i].id != 0 && seccomp_sq[i].state == 1) {
            if (best < 0 || (int32_t)(seccomp_sq[i].id - best_id) < 0) {
                best = i; best_id = seccomp_sq[i].id;
            }
        }
    }
    if (best < 0) return 0;
    seccomp_sq[best].state = 2;
    *out = seccomp_sq[best].ev;
    return 1;
}
uint32_t seccomp_super_listener_of(uint32_t id) {
    struct seccomp_super_slot* s = super_find_id(id);
    return s ? s->listener : 0xFFFFFFFFu;
}
int seccomp_super_abort(uint32_t id) {
    struct seccomp_super_slot* s = super_find_id(id);
    if (!s || s->state == 3) return -1;
    s->id = 0; s->state = 0; s->listener = 0;
    s->ev.id = 0; s->ev.kind = 0; s->ev.nr = 0; s->ev.pid = 0;
    s->ev.args[0] = s->ev.args[1] = s->ev.args[2] = 0;
    s->action = 0; s->value = 0;
    return 0;
}

int seccomp_super_reply(uint32_t id, int32_t action, int32_t value) {
    if (action < SECCOMP_SUPER_ALLOW || action > SECCOMP_SUPER_RETVAL) return -1;
    struct seccomp_super_slot* s = super_find_id(id);
    if (!s || s->state != 2) return -1;
    s->action = action;
    s->value = value;
    s->state = 3;
    return 0;
}

int seccomp_super_result(uint32_t id, int32_t* action, int32_t* value) {
    struct seccomp_super_slot* s = super_find_id(id);
    if (!s) return -1;
    if (s->state != 3) return 0;
    if (action) *action = s->action;
    if (value) *value = s->value;
    return 1;
}

int seccomp_super_consume(uint32_t id) {
    struct seccomp_super_slot* s = super_find_id(id);
    if (!s) return -1;
    if (s->state != 3) return -1;
    s->id = 0;
    s->state = 0;
    s->listener = 0;
    s->ev.id = 0;
    s->ev.kind = 0; s->ev.nr = 0; s->ev.pid = 0;
    s->ev.args[0] = s->ev.args[1] = s->ev.args[2] = 0;
    s->action = 0; s->value = 0;
    return 0;
}

int seccomp_run_data(const struct seccomp_insn* prog, int len,
                     const struct seccomp_data* data, int* out_action) {
    if (!prog || len <= 0 || len > SECCOMP_MAX_INSNS || !out_action) return -1;
    uint32_t A = 0, X = 0;
    uint32_t M[SECCOMP_SCRATCH_WORDS];
    for (int i = 0; i < SECCOMP_SCRATCH_WORDS; i++) M[i] = 0;
    int pc = 0, steps = 0;
    while (pc >= 0 && pc < len) {
        if (++steps > SECCOMP_MAX_STEPS) return -1;
        const struct seccomp_insn* in = &prog[pc];
        int tk, fk;
        switch (in->code) {
        case SECCOMP_LD_NR:   A = data ? data->nr : 0; break;
        case SECCOMP_LD_ARG0: A = data ? data->args[0] : 0; break;
        case SECCOMP_LD_ARG1: A = data ? data->args[1] : 0; break;
        case SECCOMP_LD_ARG2: A = data ? data->args[2] : 0; break;
        case SECCOMP_LD_ABS: {
            if (!data) return -1;
            uint32_t off = in->k;
            if ((off & 3u) != 0 || off + 4u > sizeof(struct seccomp_data)) return -1;
            const uint8_t* p = (const uint8_t*)data + off;
            A = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
            break;
        }
        case SECCOMP_LDX_IMM: X = in->k; break;
        case SECCOMP_LD_IND: {
            if (!data) return -1;
            uint64_t off64 = (uint64_t)in->k + (uint64_t)X;
            if (off64 + 4u > sizeof(struct seccomp_data)) return -1;
            uint32_t off = (uint32_t)off64;
            if ((off & 3u) != 0) return -1;
            const uint8_t* p = (const uint8_t*)data + off;
            A = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
            break;
        }
        case SECCOMP_ST:  if (in->k >= SECCOMP_SCRATCH_WORDS) return -1; M[in->k] = A; break;
        case SECCOMP_STX: if (in->k >= SECCOMP_SCRATCH_WORDS) return -1; M[in->k] = X; break;
        case SECCOMP_LD_MEM:  if (in->k >= SECCOMP_SCRATCH_WORDS) return -1; A = M[in->k]; break;
        case SECCOMP_LDX_MEM: if (in->k >= SECCOMP_SCRATCH_WORDS) return -1; X = M[in->k]; break;
        case SECCOMP_ALU_AND: A &= in->k; break;
        case SECCOMP_ALU_OR:  A |= in->k; break;
        case SECCOMP_ALU_ADD: A += in->k; break;
        case SECCOMP_LD_IMM:  A = in->k; break;
        case SECCOMP_ALU_SUB: A -= in->k; break;
        case SECCOMP_ALU_XOR: A ^= in->k; break;
        case SECCOMP_ALU_MUL: A *= in->k; break;
        case SECCOMP_ALU_LSH: A = (in->k >= 32) ? 0 : (A << in->k); break;
        case SECCOMP_ALU_RSH: A = (in->k >= 32) ? 0 : (A >> in->k); break;
        case SECCOMP_ALU_NEG: A = 0u - A; break;
        case SECCOMP_ALU_DIV:
            if (in->k == 0) return -1;
            A /= in->k; break;
        case SECCOMP_ALU_MOD:
            if (in->k == 0) return -1;
            A %= in->k; break;
        case SECCOMP_ALU_ARSH: {
            int32_t sa = (int32_t)A;
            uint32_t sh = in->k >= 32 ? 31 : in->k;
            A = (uint32_t)(sa >> sh);
            break;
        }
        case SECCOMP_JA: {
            int32_t off = (int32_t)in->k;
            int64_t tgt = (int64_t)pc + 1 + (int64_t)off;
            if (tgt < 0 || tgt >= (int64_t)len) return -1;
            pc = (int)tgt;
            continue;
        }
        case SECCOMP_JMP_EQ: case SECCOMP_JMP_NE:
        case SECCOMP_JMP_GT: case SECCOMP_JMP_GE:
        case SECCOMP_JMP_SET: case SECCOMP_JMP_LT: case SECCOMP_JMP_LE:
            switch (in->code) {
            case SECCOMP_JMP_EQ: tk = (A == in->k); break;
            case SECCOMP_JMP_NE: tk = (A != in->k); break;
            case SECCOMP_JMP_GT: tk = (A > in->k); break;
            case SECCOMP_JMP_GE: tk = (A >= in->k); break;
            case SECCOMP_JMP_LT: tk = (A < in->k); break;
            case SECCOMP_JMP_LE: tk = (A <= in->k); break;
            default: tk = ((A & in->k) != 0); break;
            }
            fk = !tk;
            pc = pc + 1 + (tk ? in->jt : in->jf);
            continue;
        case SECCOMP_MAP_LOOKUP: {
            uint32_t val = 0;
            int r = seccomp_map_lookup((int)in->k, (uint32_t)X, &val);
            if (r < 0) return -1;
            A = (r == 0) ? val : 0;
            break;
        }
        case SECCOMP_MAP_UPDATE:
            if (seccomp_map_update((int)in->k, (uint32_t)X, A) != 0) return -1;
            break;
        case SECCOMP_MAP_DELETE:
            if (seccomp_map_delete((int)in->k, (uint32_t)X) != 0) return -1;
            break;
        case SECCOMP_MAP_ERASE:
            if (seccomp_map_erase((int)in->k) != 0) return -1;
            break;
        case SECCOMP_RET:
        case SECCOMP_END:
            if (in->k > SECCOMP_ACT_TRACE) return -1;
            *out_action = (int)in->k;
            return 0;
        default:
            return -1;
        }
        pc++;
    }
    return -1;
}

int seccomp_run(const struct seccomp_insn* prog, int len,
                uint32_t nr, const uint32_t args[3], int* out_action) {
    struct seccomp_data d;
    d.arch = SECCOMP_AUDIT_ARCH_I386;
    d.nr = nr;
    d.instruction_pointer = 0;
    for (int i = 0; i < 6; i++)
        d.args[i] = (args && i < 3) ? args[i] : 0;
    return seccomp_run_data(prog, len, &d, out_action);
}
