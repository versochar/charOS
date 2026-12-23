#ifndef CHAROS_FS_DISKFS_VFS_H
#define CHAROS_FS_DISKFS_VFS_H

/* 1.2: diskfs (kalıcı disk FS) -> VFS adaptörü.
 * diskfs_boot*() ile mount edilmiş bir diskfs üzerinde VFS ops sağlar.
 * diskfs_vfs_init() adaptörü hazırlar ve sb'yi "/disk" yoluna mount eder.
 * diskfs_vfs_mount_at() aynı sb'yi başka bir yola (ör. mount namespace
 * içinde) mount etmek için kullanılır. Dönüş: 0 ok / -1 hata. */
#include <fs/vfs_core.h>

int diskfs_vfs_init(void);
int diskfs_vfs_mount_at(const char* path);
struct vfs_sb* diskfs_vfs_sb(void);

#endif
