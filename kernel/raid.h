//
// Created by os on 10/13/25.
//

#ifndef XV6_RISCV_OS2_RSICV_RAID_RAID_H
#define XV6_RISCV_OS2_RSICV_RAID_RAID_H
#define MAX_DISKS 7

#ifndef DISKS
#define DISKS 2
#endif

#ifndef DISK_SIZE
#define DISK_SIZE 128000000
#endif

enum RAID_TYPE {RAID0, RAID1, RAID0_1, RAID4, RAID5};

struct raid_info {
    enum RAID_TYPE type;
    int initialized;
    int disk_status[DISKS];    //0 - dead disk, 1 - free disk, 2 - in use
};

extern struct raid_info* raid_state;

void print_raid_type();

void read_RAID0(int blk_num, uchar* data);

void read_RAID1(int blk_num, uchar* data);

void read_RAID0_1(int blk_num, uchar* data);

void read_RAID4 (int blk_num, uchar* data);

void read_RAID5 (int blk_num, uchar* data);

void write_RAID0(int blk_num, uchar* data);

void write_RAID1(int blk_num, uchar* data);

void write_RAID0_1(int blk_num, uchar* data);

void write_RAID4 (int blk_num, uchar* data);

void write_RAID5 (int blk_num, uchar* data);

#endif //XV6_RISCV_OS2_RSICV_RAID_RAID_H