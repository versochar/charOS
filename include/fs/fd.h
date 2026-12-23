#ifndef CHAROS_FS_FD_H
#define CHAROS_FS_FD_H

#include <stdint.h>

#define FD_NONE 0
#define FD_FILE 1
#define FD_PIPE 2
#define FD_CONSOLE 3 // stdin/stdout/stderr (12D: OPEN bunları vermez)
#define FD_PSEUDO 4 // /proc /sys /dev sanal dosyalar (20B)
#define FD_SOCKET 5 // 5.2: soket (sock_id -> kernel/net/socket.c)

struct pipe; // forward

struct fd_entry {
    int valid;
    int type; // FD_NONE/FILE/PIPE/CONSOLE/PSEUDO
    int inode_id; // for files
    int mode;
    int offset;
    struct pipe* pipe; // for pipes
    int pipe_write; // 1=write end, 0=read end
    char pseudo[32]; // for pseudo files: "/proc/status", "/dev/null", ...
    int sock_id;     // 5.2: FD_SOCKET için soket kimliği
};

#endif
