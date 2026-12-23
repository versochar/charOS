/* 58F: cgroups v2 */
#include "arch/x86_64/longmode.h"
#define CG_MAX 32
struct cg_entry {int used; int id; char name[64];};
static struct cg_entry cg_tab[CG_MAX];
static int cg_next=1;
int cgroup64_create(const char *name,int *out){int i;if(!name||!out)return -1;for(i=0;i<CG_MAX;i++)if(!cg_tab[i].used){cg_tab[i].used=1;cg_tab[i].id=cg_next++;/* copy name */*out=cg_tab[i].id;return 0;}return -2;}
int cgroup64_destroy(int id){int i;for(i=0;i<CG_MAX;i++)if(cg_tab[i].used&&cg_tab[i].id==id){cg_tab[i].used=0;return 0;}return -1;}
int cgroup64_count(int *out){int i,c=0;if(!out)return -1;for(i=0;i<CG_MAX;i++)if(cg_tab[i].used)c++;*out=c;return 0;}

/* ============================================================
 * 42F: yol-tabanlı cgroup v2 arayüzü (denetleyici limitleri + görevler)
 * ============================================================ */
#define CG_PATH 16
#define CG_PATHLEN 128
#define CG_MAXTASKS 32

struct cg_path_ent {
    int used;
    char path[CG_PATHLEN];
    u64 mem, cpu, io, pids;
    int tasks[CG_MAXTASKS];
    int ntask;
};
static struct cg_path_ent cgp[CG_PATH];

static int cg_streq(const char *a, const char *b) {
    int i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == b[i];
}
static void cg_scopy(char *d, const char *s, int n) {
    int i;
    for (i = 0; i + 1 < n && s[i]; i++) d[i] = s[i];
    d[i] = 0;
}
static struct cg_path_ent *cg_find(const char *p) {
    if (!p) return 0;
    for (int i = 0; i < CG_PATH; i++)
        if (cgp[i].used && cg_streq(cgp[i].path, p)) return &cgp[i];
    return 0;
}
static u64 *cg_limit_slot(struct cg_path_ent *e, const char *ctrl) {
    if (!ctrl) return 0;
    if (cg_streq(ctrl, "memory")) return &e->mem;
    if (cg_streq(ctrl, "cpu")) return &e->cpu;
    if (cg_streq(ctrl, "io")) return &e->io;
    if (cg_streq(ctrl, "pids")) return &e->pids;
    return 0;
}

int cgroup64_mkdir(const char *path) {
    if (!path || path[0] != '/') return -1; /* mutlak yol şart */
    if (cg_find(path)) return -1;           /* zaten var */
    for (int i = 0; i < CG_PATH; i++) {
        if (!cgp[i].used) {
            cgp[i].used = 1;
            cg_scopy(cgp[i].path, path, CG_PATHLEN);
            return 0;
        }
    }
    return -2;
}

int cgroup64_set_limit(const char *path, const char *ctrl, u64 value) {
    struct cg_path_ent *e = cg_find(path);
    if (!e) return -1;
    u64 *slot = cg_limit_slot(e, ctrl);
    if (!slot) return -1;
    *slot = value;
    return 0;
}

int cgroup64_get_limit(const char *path, const char *ctrl, u64 *out) {
    if (!out) return -1;
    struct cg_path_ent *e = cg_find(path);
    if (!e) return -1;
    u64 *slot = cg_limit_slot(e, ctrl);
    if (!slot) return -1;
    *out = *slot;
    return 0;
}

int cgroup64_add_task(const char *path, int pid) {
    struct cg_path_ent *e = cg_find(path);
    if (!e || pid <= 0) return -1;
    for (int i = 0; i < e->ntask; i++)
        if (e->tasks[i] == pid) return 0; /* çift kayıt sorunsuz */
    if (e->ntask >= CG_MAXTASKS) return -2;
    e->tasks[e->ntask++] = pid;
    return 0;
}

int cgroup64_tasks(const char *path) {
    struct cg_path_ent *e = cg_find(path);
    return e ? e->ntask : -1;
}
