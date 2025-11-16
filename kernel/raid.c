#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "fs.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "raid.h"
#include "stat.h"
#include "proc.h"

struct raid_info* raid_state;

void print_raid_type(){
    switch(raid_state->type){
case 0:
printf("RAID0\n");
break;

case 1:
printf("RAID1\n");
break;

case 2:
printf("RAID0_1\n");
break;

case 3:
printf("RAID4\n");
break;

case 4:
printf("RAID5\n");
break;

}

}


void read_RAID0(int blk_num, uchar* data){
  int disk_num;
  disk_num = (blk_num % DISKS) + 1;
  if(raid_state->disk_status[disk_num-1] == 0){
      printf("RAID FAILED\n");
      return;
  }
  blk_num = blk_num / DISKS + 1;
  read_block(disk_num, blk_num, data);
}

void read_RAID1(int blk_num, uchar* data){

  int i;
  blk_num++;
  for(i=0; i<DISKS; i++){
    if(raid_state->disk_status[i] == 1){
        read_block(i+1, blk_num, data);
        return;
    }
  }
  printf("RAID FAILED\n");
}

void read_RAID0_1(int blk_num, uchar* data){

  int disk_num;
  disk_num = (blk_num % (DISKS/2)) + 1;
  blk_num = blk_num / (DISKS/2) + 1;
  for(int i=disk_num; i <= DISKS; i+=2){
    if(raid_state->disk_status[i-1] == 1){
      read_block(i, blk_num, data);
      return;
    }
  }
  printf("RAID FAILED\n");
}

void xor_arrays(char* dst, char* src, int n){
  for(int i=0; i<n; i++){
    dst[i] ^= src[i];
  }
}

void read_RAID4(int blk_num, uchar* data){

  int disk_num;
  disk_num = (blk_num % (DISKS-1)) + 1;
  blk_num = blk_num / (DISKS-1) + 1;
  if(raid_state->disk_status[disk_num-1] == 1){
    read_block(disk_num, blk_num, data);
    return;
  } else {
    char kernel_buf[1024];
    for(int i = 0; i < 1024; i++){
      data[i] = 0;
      kernel_buf[i] = 0;
    }

    for(int i=1; i<=DISKS; i++){
      if(i==disk_num){continue;}

      if(raid_state->disk_status[i-1] == 0){
        printf("RAID FAILED\n");
        return;
      }
      read_block(i, blk_num, (uchar*)kernel_buf);
      xor_arrays((char*)data, kernel_buf, 1024);
    }
  }
}

void read_RAID5(int blk_num, uchar* data){
  int disk_num;

  int stripe = blk_num / (DISKS-1);
  int offset = blk_num % (DISKS-1);
  int parity_disk = stripe % DISKS;

  if (offset < parity_disk){
    disk_num = offset;
  } else {
    disk_num = offset + 1;
  }
  disk_num++;
  parity_disk++;
  blk_num = stripe+1;
  if(raid_state->disk_status[disk_num-1] == 1){
    read_block(disk_num, blk_num, data);
    return;
  } else {
    char kernel_buf[1024];
    for(int i = 0; i < 1024; i++){
      data[i] = 0;
      kernel_buf[i] = 0;
    }

    for(int i=1; i<=DISKS; i++){
      if(i==disk_num){continue;}

      if(raid_state->disk_status[i-1] == 0){
        printf("RAID FAILED\n");
        return;
      }
      read_block(i, blk_num, (uchar*)kernel_buf);
      xor_arrays((char*)data, kernel_buf, 1024);
    }
  }

}

void write_RAID0(int blk_num, uchar* data){
  int disk_num;
  disk_num = (blk_num % DISKS) + 1;
  if(raid_state->disk_status[disk_num-1] == 0){
      printf("RAID FAILED\n");
      return;
  }
  blk_num = blk_num / DISKS + 1;
  write_block(disk_num, blk_num, data);
}


void write_RAID1(int blk_num, uchar* data){
  blk_num++;
  for(int i=0; i<DISKS; i++){
      if(raid_state->disk_status[i] == 1){
        write_block(i+1, blk_num, data);
      }
  }
}

void write_RAID0_1(int blk_num, uchar* data){
  int disk_num;
  disk_num = (blk_num % (DISKS/2)) + 1;
  blk_num = blk_num / (DISKS/2) + 1;
  for(int i=disk_num; i <= DISKS; i+=2){
    if(raid_state->disk_status[i-1] == 1){
      write_block(i, blk_num, data);
    }
  }
}

void write_RAID4(int blk_num, uchar* data){
  int disk_num;
  char old_data[1024];
  char parity[1024];

  disk_num = (blk_num % (DISKS-1)) + 1;
  blk_num = blk_num / (DISKS-1) + 1;
  read_block(disk_num, blk_num, (uchar*)old_data);
  read_block(DISKS, blk_num, (uchar*)parity);
  xor_arrays(old_data, (char*)data, 1024);
  xor_arrays(parity, old_data, 1024);
  write_block(disk_num, blk_num, data);
  write_block(DISKS, blk_num, (uchar*)parity);
}

void write_RAID5(int blk_num, uchar* data){
  int disk_num;
  char old_data[1024];
  char parity[1024];

  int stripe = blk_num / (DISKS-1);
  int offset = blk_num % (DISKS-1);
  int parity_disk = stripe % DISKS;

  if (offset < parity_disk){
    disk_num = offset;
  } else {
    disk_num = offset + 1;
  }
  disk_num++;
  parity_disk++;
  blk_num = stripe+1;
  read_block(disk_num, blk_num, (uchar*)old_data);
  read_block(parity_disk, blk_num, (uchar*)parity);
  xor_arrays(old_data, (char*)data, 1024);
  xor_arrays(parity, old_data, 1024);
  write_block(disk_num, blk_num, data);
  write_block(parity_disk, blk_num, (uchar*)parity);
}