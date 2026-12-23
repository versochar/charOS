/* M1E: 64-bit IPC mesaj kanali — tek sunucu, 8 istemci baglantisi, 64B sabit
 * mesaj. (Host testli durum-modeli ipc64.c ile isim cakismamasi icin
 * ipcchan_* adlari kullanilir.) Mesaj zarfinda source alani (offset 56)
 * kernel tarafindan doldurulur: sunucu kuyrugunda kaynak conn_id, istemci
 * kuyrugunda server_id (1). */
#include "arch/x86_64/longmode.h"

#define IPC_MAX_CONNS     8
#define IPC_CLIENT_Q      512
#define IPC_SERVER_Q      256

struct ipc_conn {
    int used;
    int id;
    u32 client_pid;
    u8 q[IPC_CLIENT_Q][K64_IPC_MSG_SIZE];
    u32 head, tail, count;
};

struct ipc_srv_msg {
    int conn_id;
    u8 msg[K64_IPC_MSG_SIZE];
};

static int ipc_srv_used = 0;
static u32 ipc_srv_owner = 0;
static int ipc_next_conn = 2; /* 1 sunucu id'si */
static struct ipc_conn ipc_conns[IPC_MAX_CONNS];
static struct ipc_srv_msg ipc_srv_q[IPC_SERVER_Q];
static u32 ipc_srv_head = 0, ipc_srv_tail = 0, ipc_srv_count = 0;

static void ipc_zero(void *p, u64 n) { u8 *b = (u8 *)p; for (u64 i = 0; i < n; i++) b[i] = 0; }
static void ipc_copy(u8 *d, const u8 *s, u64 n) { for (u64 i = 0; i < n; i++) d[i] = s[i]; }
static void ipc_put32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}

int ipcchan_init(void) {
    ipc_srv_used = 0; ipc_srv_owner = 0; ipc_next_conn = 2;
    ipc_srv_head = ipc_srv_tail = ipc_srv_count = 0;
    for (int i = 0; i < IPC_MAX_CONNS; i++) ipc_zero(&ipc_conns[i], sizeof(ipc_conns[i]));
    for (int i = 0; i < IPC_SERVER_Q; i++) ipc_zero(&ipc_srv_q[i], sizeof(ipc_srv_q[i]));
    return 0;
}

static struct ipc_conn *ipc_find_conn(int id) {
    for (int i = 0; i < IPC_MAX_CONNS; i++)
        if (ipc_conns[i].used && ipc_conns[i].id == id) return &ipc_conns[i];
    return 0;
}
static struct ipc_conn *ipc_find_client(u32 pid) {
    for (int i = 0; i < IPC_MAX_CONNS; i++)
        if (ipc_conns[i].used && ipc_conns[i].client_pid == pid) return &ipc_conns[i];
    return 0;
}
static void ipc_purge_server_q(int conn_id) {
    if (ipc_srv_count == 0) return;
    u32 n = 0;
    u32 base = ipc_srv_tail;
    for (u32 i = 0; i < ipc_srv_count; i++) {
        u32 idx = (base + i) % IPC_SERVER_Q;
        if (ipc_srv_q[idx].conn_id == conn_id) continue;
        u32 didx = (base + n) % IPC_SERVER_Q;
        if (didx != idx) ipc_srv_q[didx] = ipc_srv_q[idx];
        n++;
    }
    ipc_srv_head = (base + n) % IPC_SERVER_Q;
    ipc_srv_count = n;
}
static void ipc_drop_conn(struct ipc_conn *c) {
    if (!c) return;
    int cid = c->id;
    ipc_purge_server_q(cid);
    ipc_zero(c, sizeof(*c));
}
static void ipc_shutdown_server(void) {
    for (int i = 0; i < IPC_MAX_CONNS; i++) ipc_zero(&ipc_conns[i], sizeof(ipc_conns[i]));
    for (int i = 0; i < IPC_SERVER_Q; i++) ipc_zero(&ipc_srv_q[i], sizeof(ipc_srv_q[i]));
    ipc_srv_head = ipc_srv_tail = ipc_srv_count = 0;
    ipc_srv_used = 0; ipc_srv_owner = 0;
}

int ipcchan_listen(u32 owner_pid) {
    if (ipc_srv_used) return owner_pid == ipc_srv_owner ? K64_IPC_SERVER_ID : -1;
    ipc_srv_used = 1;
    ipc_srv_owner = owner_pid;
    return K64_IPC_SERVER_ID;
}

int ipcchan_connect(u32 caller_pid) {
    if (!ipc_srv_used) return -1;
    for (int i = 0; i < IPC_MAX_CONNS; i++) {
        if (ipc_conns[i].used) continue;
        struct ipc_conn *c = &ipc_conns[i];
        ipc_zero(c, sizeof(*c));
        c->used = 1;
        c->id = ipc_next_conn++;
        if (ipc_next_conn < 2) ipc_next_conn = 2;
        c->client_pid = caller_pid;
        return c->id;
    }
    return -1;
}

int ipcchan_send(u32 caller_pid, int id, const u8 *msg64) {
    if (!ipc_srv_used || !msg64) return -1;
    u8 m[K64_IPC_MSG_SIZE];
    ipc_copy(m, msg64, K64_IPC_MSG_SIZE);
    if (caller_pid == ipc_srv_owner) {
        /* Sunucu -> istemci: id = conn_id */
        struct ipc_conn *c = ipc_find_conn(id);
        if (!c) return -1;
        if (c->count >= IPC_CLIENT_Q) return -1;
        ipc_put32(m + K64_IPC_SOURCE_OFF, (u32)K64_IPC_SERVER_ID);
        u32 idx = (c->head) % IPC_CLIENT_Q;
        ipc_copy(c->q[idx], m, K64_IPC_MSG_SIZE);
        c->head = (c->head + 1u) % IPC_CLIENT_Q;
        c->count++;
        return 0;
    }
    /* Istemci -> sunucu: id = server_id */
    if (id != K64_IPC_SERVER_ID) return -1;
    struct ipc_conn *c = ipc_find_client(caller_pid);
    if (!c) return -1;
    if (ipc_srv_count >= IPC_SERVER_Q) return -1;
    ipc_put32(m + K64_IPC_SOURCE_OFF, (u32)c->id);
    u32 idx = (ipc_srv_head) % IPC_SERVER_Q;
    ipc_srv_q[idx].conn_id = c->id;
    ipc_copy(ipc_srv_q[idx].msg, m, K64_IPC_MSG_SIZE);
    ipc_srv_head = (ipc_srv_head + 1u) % IPC_SERVER_Q;
    ipc_srv_count++;
    return 0;
}

int ipcchan_recv(u32 caller_pid, int id, u8 *out64) {
    if (!ipc_srv_used || !out64) return -1;
    if (caller_pid == ipc_srv_owner) {
        if (id != K64_IPC_SERVER_ID) return -1;
        if (ipc_srv_count == 0) return 0;
        u32 idx = ipc_srv_tail % IPC_SERVER_Q;
        ipc_copy(out64, ipc_srv_q[idx].msg, K64_IPC_MSG_SIZE);
        ipc_put32(out64 + K64_IPC_SOURCE_OFF, (u32)ipc_srv_q[idx].conn_id);
        ipc_srv_tail = (ipc_srv_tail + 1u) % IPC_SERVER_Q;
        ipc_srv_count--;
        return 1;
    }
    struct ipc_conn *c = ipc_find_conn(id);
    if (!c || c->client_pid != caller_pid) return -1;
    if (c->count == 0) return 0;
    u32 idx = c->tail % IPC_CLIENT_Q;
    ipc_copy(out64, c->q[idx], K64_IPC_MSG_SIZE);
    ipc_put32(out64 + K64_IPC_SOURCE_OFF, (u32)K64_IPC_SERVER_ID);
    c->tail = (c->tail + 1u) % IPC_CLIENT_Q;
    c->count--;
    return 1;
}

int ipcchan_close(u32 caller_pid, int id) {
    if (!ipc_srv_used) return -1;
    if (caller_pid == ipc_srv_owner) {
        if (id == K64_IPC_SERVER_ID) {
            ipc_shutdown_server();
            return 0;
        }
        struct ipc_conn *c = ipc_find_conn(id);
        if (!c) return -1;
        ipc_drop_conn(c);
        return 0;
    }
    struct ipc_conn *c = ipc_find_conn(id);
    if (!c || c->client_pid != caller_pid) return -1;
    ipc_drop_conn(c);
    return 0;
}

void ipcchan_task_exit(u32 pid) {
    if (!ipc_srv_used) return;
    if (pid == ipc_srv_owner) { ipc_shutdown_server(); return; }
    for (int i = 0; i < IPC_MAX_CONNS; i++) {
        if (ipc_conns[i].used && ipc_conns[i].client_pid == pid)
            ipc_drop_conn(&ipc_conns[i]);
    }
}
