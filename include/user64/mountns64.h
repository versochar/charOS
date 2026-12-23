/* Faz 4.5: hedef-ici mount namespace yardimcisi (VFS bind gorunumu). */
#ifndef CHAROS_USER_MOUNTNS64_H
#define CHAROS_USER_MOUNTNS64_H

#include "user64/charos64.h"

static inline int mountns64_add_std(const char *root) {
    if (!root || root[0] != '/') return -1;
    if (u_mountns_add(root, "/", 0) != 0) return -1;
    if (u_mountns_add(root, root, 0) != 0) return -1;
    if (u_mountns_add("/boot/apps", "/boot/apps", U_MNT_RO) != 0) return -1;
    if (u_mountns_add("/etc/ssl/certs", "/etc/ssl/certs", U_MNT_RO) != 0) return -1;
    if (u_mountns_add("/proc", "/proc", U_MNT_RO) != 0) return -1;
    if (u_mountns_add("/dev", "/dev", U_MNT_RO) != 0) return -1;
    return 0;
}

#endif
