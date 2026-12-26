#pragma once

// mount.c
int fs_super_extract(devst_t *blkdev, const char *fstype, superblk_t **super);
