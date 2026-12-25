#pragma once

// mount.c
int fs_mount_extract(devst_t *blkdev, const char *fstype, superblk_t **super);
