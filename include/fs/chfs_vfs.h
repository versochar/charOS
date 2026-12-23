#ifndef CHAROS_FS_CHFS_VFS_H
#define CHAROS_FS_CHFS_VFS_H

/* chFS'yi VFS çekirdeğine bağlayan adaptör.
 * chfs_vfs_init(), chFS'nin kök inode'unu VFS'te "/" yoluna mount eder;
 * sonrasında vfs_open/vfs_read/vfs_mkdir/... çağrıları chFS üzerinde çalışır.
 * Ön koşul: chfs_init() daha önce çağrılmış olmalıdır. Dönüş: 0 ok / -1. */
int chfs_vfs_init(void);
/* chFS VFS superblock'u (vfs_mount ile başka yola mount için) */
struct vfs_sb;
struct vfs_sb* chfs_vfs_sb(void);

#endif
