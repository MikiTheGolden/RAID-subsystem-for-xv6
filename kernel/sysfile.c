//
// File-system system calls.
// Mostly argument checking, since we don't trust
// user code, and calls into file.c and fs.c.
//

#include "types.h"
#include "raid.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "stat.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"
#include "fcntl.h"


// Fetch the nth word-sized system call argument as a file descriptor
// and return both the descriptor and the corresponding struct file.
static int
argfd(int n, int *pfd, struct file **pf)
{
  int fd;
  struct file *f;

  argint(n, &fd);
  if(fd < 0 || fd >= NOFILE || (f=myproc()->ofile[fd]) == 0)
    return -1;
  if(pfd)
    *pfd = fd;
  if(pf)
    *pf = f;
  return 0;
}

// Allocate a file descriptor for the given file.
// Takes over file reference from caller on success.
static int
fdalloc(struct file *f)
{
  int fd;
  struct proc *p = myproc();

  for(fd = 0; fd < NOFILE; fd++){
    if(p->ofile[fd] == 0){
      p->ofile[fd] = f;
      return fd;
    }
  }
  return -1;
}

uint64
sys_dup(void)
{
  struct file *f;
  int fd;

  if(argfd(0, 0, &f) < 0)
    return -1;
  if((fd=fdalloc(f)) < 0)
    return -1;
  filedup(f);
  return fd;
}

uint64
sys_read(void)
{
  struct file *f;
  int n;
  uint64 p;

  argaddr(1, &p);
  argint(2, &n);
  if(argfd(0, 0, &f) < 0)
    return -1;
  return fileread(f, p, n);
}

uint64
sys_write(void)
{
  struct file *f;
  int n;
  uint64 p;
  
  argaddr(1, &p);
  argint(2, &n);
  if(argfd(0, 0, &f) < 0)
    return -1;

  return filewrite(f, p, n);
}

uint64
sys_close(void)
{
  int fd;
  struct file *f;

  if(argfd(0, &fd, &f) < 0)
    return -1;
  myproc()->ofile[fd] = 0;
  fileclose(f);
  return 0;
}

uint64
sys_fstat(void)
{
  struct file *f;
  uint64 st; // user pointer to struct stat

  argaddr(1, &st);
  if(argfd(0, 0, &f) < 0)
    return -1;
  return filestat(f, st);
}

// Create the path new as a link to the same inode as old.
uint64
sys_link(void)
{
  char name[DIRSIZ], new[MAXPATH], old[MAXPATH];
  struct inode *dp, *ip;

  if(argstr(0, old, MAXPATH) < 0 || argstr(1, new, MAXPATH) < 0)
    return -1;

  begin_op();
  if((ip = namei(old)) == 0){
    end_op();
    return -1;
  }

  ilock(ip);
  if(ip->type == T_DIR){
    iunlockput(ip);
    end_op();
    return -1;
  }

  ip->nlink++;
  iupdate(ip);
  iunlock(ip);

  if((dp = nameiparent(new, name)) == 0)
    goto bad;
  ilock(dp);
  if(dp->dev != ip->dev || dirlink(dp, name, ip->inum) < 0){
    iunlockput(dp);
    goto bad;
  }
  iunlockput(dp);
  iput(ip);

  end_op();

  return 0;

bad:
  ilock(ip);
  ip->nlink--;
  iupdate(ip);
  iunlockput(ip);
  end_op();
  return -1;
}

// Is the directory dp empty except for "." and ".." ?
static int
isdirempty(struct inode *dp)
{
  int off;
  struct dirent de;

  for(off=2*sizeof(de); off<dp->size; off+=sizeof(de)){
    if(readi(dp, 0, (uint64)&de, off, sizeof(de)) != sizeof(de))
      panic("isdirempty: readi");
    if(de.inum != 0)
      return 0;
  }
  return 1;
}

uint64
sys_unlink(void)
{
  struct inode *ip, *dp;
  struct dirent de;
  char name[DIRSIZ], path[MAXPATH];
  uint off;

  if(argstr(0, path, MAXPATH) < 0)
    return -1;

  begin_op();
  if((dp = nameiparent(path, name)) == 0){
    end_op();
    return -1;
  }

  ilock(dp);

  // Cannot unlink "." or "..".
  if(namecmp(name, ".") == 0 || namecmp(name, "..") == 0)
    goto bad;

  if((ip = dirlookup(dp, name, &off)) == 0)
    goto bad;
  ilock(ip);

  if(ip->nlink < 1)
    panic("unlink: nlink < 1");
  if(ip->type == T_DIR && !isdirempty(ip)){
    iunlockput(ip);
    goto bad;
  }

  memset(&de, 0, sizeof(de));
  if(writei(dp, 0, (uint64)&de, off, sizeof(de)) != sizeof(de))
    panic("unlink: writei");
  if(ip->type == T_DIR){
    dp->nlink--;
    iupdate(dp);
  }
  iunlockput(dp);

  ip->nlink--;
  iupdate(ip);
  iunlockput(ip);

  end_op();

  return 0;

bad:
  iunlockput(dp);
  end_op();
  return -1;
}

static struct inode*
create(char *path, short type, short major, short minor)
{
  struct inode *ip, *dp;
  char name[DIRSIZ];

  if((dp = nameiparent(path, name)) == 0)
    return 0;

  ilock(dp);

  if((ip = dirlookup(dp, name, 0)) != 0){
    iunlockput(dp);
    ilock(ip);
    if(type == T_FILE && (ip->type == T_FILE || ip->type == T_DEVICE))
      return ip;
    iunlockput(ip);
    return 0;
  }

  if((ip = ialloc(dp->dev, type)) == 0){
    iunlockput(dp);
    return 0;
  }

  ilock(ip);
  ip->major = major;
  ip->minor = minor;
  ip->nlink = 1;
  iupdate(ip);

  if(type == T_DIR){  // Create . and .. entries.
    // No ip->nlink++ for ".": avoid cyclic ref count.
    if(dirlink(ip, ".", ip->inum) < 0 || dirlink(ip, "..", dp->inum) < 0)
      goto fail;
  }

  if(dirlink(dp, name, ip->inum) < 0)
    goto fail;

  if(type == T_DIR){
    // now that success is guaranteed:
    dp->nlink++;  // for ".."
    iupdate(dp);
  }

  iunlockput(dp);

  return ip;

 fail:
  // something went wrong. de-allocate ip.
  ip->nlink = 0;
  iupdate(ip);
  iunlockput(ip);
  iunlockput(dp);
  return 0;
}

uint64
sys_open(void)
{
  char path[MAXPATH];
  int fd, omode;
  struct file *f;
  struct inode *ip;
  int n;

  argint(1, &omode);
  if((n = argstr(0, path, MAXPATH)) < 0)
    return -1;

  begin_op();

  if(omode & O_CREATE){
    ip = create(path, T_FILE, 0, 0);
    if(ip == 0){
      end_op();
      return -1;
    }
  } else {
    if((ip = namei(path)) == 0){
      end_op();
      return -1;
    }
    ilock(ip);
    if(ip->type == T_DIR && omode != O_RDONLY){
      iunlockput(ip);
      end_op();
      return -1;
    }
  }

  if(ip->type == T_DEVICE && (ip->major < 0 || ip->major >= NDEV)){
    iunlockput(ip);
    end_op();
    return -1;
  }

  if((f = filealloc()) == 0 || (fd = fdalloc(f)) < 0){
    if(f)
      fileclose(f);
    iunlockput(ip);
    end_op();
    return -1;
  }

  if(ip->type == T_DEVICE){
    f->type = FD_DEVICE;
    f->major = ip->major;
  } else {
    f->type = FD_INODE;
    f->off = 0;
  }
  f->ip = ip;
  f->readable = !(omode & O_WRONLY);
  f->writable = (omode & O_WRONLY) || (omode & O_RDWR);

  if((omode & O_TRUNC) && ip->type == T_FILE){
    itrunc(ip);
  }

  iunlock(ip);
  end_op();

  return fd;
}

uint64
sys_mkdir(void)
{
  char path[MAXPATH];
  struct inode *ip;

  begin_op();
  if(argstr(0, path, MAXPATH) < 0 || (ip = create(path, T_DIR, 0, 0)) == 0){
    end_op();
    return -1;
  }
  iunlockput(ip);
  end_op();
  return 0;
}

uint64
sys_mknod(void)
{
  struct inode *ip;
  char path[MAXPATH];
  int major, minor;

  begin_op();
  argint(1, &major);
  argint(2, &minor);
  if((argstr(0, path, MAXPATH)) < 0 ||
     (ip = create(path, T_DEVICE, major, minor)) == 0){
    end_op();
    return -1;
  }
  iunlockput(ip);
  end_op();
  return 0;
}

uint64
sys_chdir(void)
{
  char path[MAXPATH];
  struct inode *ip;
  struct proc *p = myproc();
  
  begin_op();
  if(argstr(0, path, MAXPATH) < 0 || (ip = namei(path)) == 0){
    end_op();
    return -1;
  }
  ilock(ip);
  if(ip->type != T_DIR){
    iunlockput(ip);
    end_op();
    return -1;
  }
  iunlock(ip);
  iput(p->cwd);
  end_op();
  p->cwd = ip;
  return 0;
}

uint64
sys_exec(void)
{
  char path[MAXPATH], *argv[MAXARG];
  int i;
  uint64 uargv, uarg;

  argaddr(1, &uargv);
  if(argstr(0, path, MAXPATH) < 0) {
    return -1;
  }
  memset(argv, 0, sizeof(argv));
  for(i=0;; i++){
    if(i >= NELEM(argv)){
      goto bad;
    }
    if(fetchaddr(uargv+sizeof(uint64)*i, (uint64*)&uarg) < 0){
      goto bad;
    }
    if(uarg == 0){
      argv[i] = 0;
      break;
    }
    argv[i] = kalloc();
    if(argv[i] == 0)
      goto bad;
    if(fetchstr(uarg, argv[i], PGSIZE) < 0)
      goto bad;
  }

  int ret = exec(path, argv);

  for(i = 0; i < NELEM(argv) && argv[i] != 0; i++)
    kfree(argv[i]);

  return ret;

 bad:
  for(i = 0; i < NELEM(argv) && argv[i] != 0; i++)
    kfree(argv[i]);
  return -1;
}

uint64
sys_pipe(void)
{
  uint64 fdarray; // user pointer to array of two integers
  struct file *rf, *wf;
  int fd0, fd1;
  struct proc *p = myproc();

  argaddr(0, &fdarray);
  if(pipealloc(&rf, &wf) < 0)
    return -1;
  fd0 = -1;
  if((fd0 = fdalloc(rf)) < 0 || (fd1 = fdalloc(wf)) < 0){
    if(fd0 >= 0)
      p->ofile[fd0] = 0;
    fileclose(rf);
    fileclose(wf);
    return -1;
  }
  if(copyout(p->pagetable, fdarray, (char*)&fd0, sizeof(fd0)) < 0 ||
     copyout(p->pagetable, fdarray+sizeof(fd0), (char *)&fd1, sizeof(fd1)) < 0){
    p->ofile[fd0] = 0;
    p->ofile[fd1] = 0;
    fileclose(rf);
    fileclose(wf);
    return -1;
  }
  return 0;
}

uint64
sys_init_raid(void)
{
  enum RAID_TYPE type;
  if(raid_state == 0){ raid_state = kalloc(); printf("------------------------- ALLOCATING MEMORY ------------------------- ");}

  argint(0, (int*)&type);
  if(type < 0 || type > 4){
    printf("Invalid raid type\n");
    return -1;
  }
  read_block(1, 0, (uchar*)raid_state);

  if(raid_state->initialized == 1){
        printf("RAID already initialized: ");
        print_raid_type();
        return 0;
    }
    for(int i = 0; i < DISKS; i++){

        raid_state->disk_status[i] = 1;
    }
  raid_state->type = type;

  switch(type){
    case RAID0:
    printf("Initing raid with type RAID0\n");
    if(DISKS < 2){
        printf("Not enough disks for RAID0\n");

    }
    break;

    case RAID1:
    printf("Initing raid with type RAID1\n");
    if(DISKS < 2){
        printf("Not enough disks for RAID1\n");
        return -2;
    }
    break;

    case RAID0_1:
    printf("Initing raid with type RAID0_1\n");

    if(DISKS < 4){
        printf("Not enough disks for RAID0_1\n");
        return -2;
    } else if (DISKS % 2 == 1){
        printf("RAID0_1 needs an even number of disks\n");
        return -2;
    }
    break;

    case RAID4:
    printf("Initing raid with type RAID4\n");
    if(DISKS < 3){
        printf("Not enough disks for RAID4\n");
        return -2;
    }
    break;

    case RAID5:
    printf("Initing raid with type RAID5\n");
    if(DISKS < 3){
        printf("Not enough disks for RAID5\n");
        return -2;
    }
    break;

    default:
    printf("Invalid raid type\n");
    return -1;
}
    raid_state->initialized = 1;
    write_block(1, 0, (uchar*)raid_state);
  return 0;

}

uint64
sys_read_raid(void)
{
  if(raid_state == 0) {
    printf("RAID not initialized\n");
    return -1;
  }

  int blk_num;
  argint(0, (int*)&blk_num);
  if (blk_num < 0) {
    printf("Invalid block number\n");
    return -1;
  }

  char kernel_buf[1024];

  uint64 data;
  argaddr(1, &data);
  if (data == 0){
    printf("Allocated memory required for pointer argument\n");
    return -1;
  }
  read_block(1, 0,(uchar*)raid_state);
  if(raid_state->initialized == 0){
    printf("RAID not initialized\n");
    return -1;
  }
  switch(raid_state->type){
  case RAID0:
    read_RAID0(blk_num, (uchar*)kernel_buf);


    break;
  case RAID1:
    read_RAID1(blk_num, (uchar*)kernel_buf);
    break;
  case RAID0_1:
    read_RAID0_1(blk_num, (uchar*)kernel_buf);
    break;
  case RAID4:
    read_RAID4(blk_num, (uchar*)kernel_buf);
    break;
  case RAID5:
    read_RAID5(blk_num, (uchar*)kernel_buf);
  break;
  default:
    printf("Invalid raid type\n");
  return -1;
  }
  if(copyout(myproc()->pagetable, data, (char*)kernel_buf, 1024) < 0){
    printf("Failed to copy kernel buffer\n");
    return -1;
  }
  return 0;

}

uint64
sys_write_raid(void)
{
  if(raid_state == 0) {
    printf("RAID not initialized\n");
    return -1;
  }

  int blk_num;
  argint(0, (int*)&blk_num);
  if (blk_num < 0) {
    printf("Invalid block number\n");
    return -1;
  }

  char kernel_buf[1024];

  uint64 data;
  argaddr(1, &data);
  if (data == 0){
    printf("Allocated memory required for pointer argument\n");
    return -1;
  }
  read_block(1, 0,(uchar*)raid_state);
  if(raid_state->initialized == 0){
    printf("RAID not initialized\n");
    return -1;
  }

  if(copyin(myproc()->pagetable, kernel_buf, data, 1024) < 0){
    printf("Failed to copy to kernel buffer\n");
    return -1;
  }
  //printf("Type: %d\n",raid_state->type);
  switch(raid_state->type){
    case RAID0:
      write_RAID0(blk_num, (uchar*)kernel_buf);


      break;
    case RAID1:
      write_RAID1(blk_num, (uchar*)kernel_buf);
      break;
    case RAID0_1:
      write_RAID0_1(blk_num, (uchar*)kernel_buf);
      break;
    case RAID4:
      //printf("%p\n", raid_state);
      write_RAID4(blk_num, (uchar*)kernel_buf);
      break;
    case RAID5:
      write_RAID5(blk_num, (uchar*)kernel_buf);
      break;
    default:
      printf("Invalid raid type\n");
      return -1;
  }
  return 0;
}

uint64
sys_disk_fail_raid(void)
{
    int disk_num;
  if(raid_state == 0){ raid_state = kalloc(); printf("------------------------- ALLOCATING MEMORY ------------------------- ");}
    argint(0, (int*)&disk_num);
    read_block(1, 0, (uchar*)raid_state);
    if(raid_state->initialized != 1){
        printf("RAID is not initialized\n");
        return -1;
    }
    if(disk_num < 1 || disk_num > DISKS){
        printf("Invalid disk number\n");
        return -2;
    }
    if(raid_state->disk_status[disk_num-1] == 0){
        printf("Disk already failed\n");
        return -3;
    }
    raid_state->disk_status[disk_num-1] = 0;
    write_block(1, 0, (uchar*)raid_state);
    return 0;
}


uint64
sys_disk_repaired_raid(void)
{
    int disk_num;
  if(raid_state == 0){ raid_state = kalloc(); printf("------------------------- ALLOCATING MEMORY ------------------------- ");}
    argint(0, (int*)&disk_num);
    read_block(1, 0, (uchar*)raid_state);
    if(raid_state->initialized != 1){
        printf("RAID is not initialized\n");
        return -1;
    }
    if(disk_num < 1 || disk_num > DISKS){
        printf("Invalid disk number\n");
        return -2;
    }
    if(raid_state->disk_status[disk_num-1] == 1){
        printf("Disk already working\n");
        return -3;
    }
    raid_state->disk_status[disk_num-1] = 1;
    write_block(1, 0, (uchar*)raid_state);
    return 0;
}

uint64
sys_info_raid(void)
{
    printf("RAID INFO\n");
  if(raid_state == 0){ raid_state = kalloc(); printf("------------------------- ALLOCATING MEMORY ------------------------- ");}
    read_block(1, 0, (uchar*)raid_state);
    if(raid_state->initialized != 1){
        printf("RAID is not initialized\n");
        return -1;
    }
  uint* blkn;
  uint* blks;
  uint* diskn;
  uint k_blkn, k_blks, k_diskn;
  k_diskn = DISKS;
  k_blks = BSIZE;
  argaddr(0, (uint64*)&blkn);
  argaddr(1, (uint64*)&blks);
  argaddr(2, (uint64*)&diskn);
  copyout(myproc()->pagetable, (uint64)diskn, (char*)&k_diskn, 4);
  copyout(myproc()->pagetable, (uint64)blks, (char*)&k_blks, 4);
  switch(raid_state->type){




      case RAID0:
      k_blkn = (DISKS*(DISK_SIZE/BSIZE)) - DISKS;

      break;
      case RAID1:
      k_blkn = DISK_SIZE/BSIZE - 1;
      break;
      case RAID0_1:
      k_blkn = ((DISKS*(DISK_SIZE/BSIZE)) - DISKS)/2;
      break;
      case RAID4:
      k_blkn = ((DISKS-1)*(DISK_SIZE/BSIZE)) - DISKS+1;
      break;
      case RAID5:
      k_blkn = ((DISKS-1)*(DISK_SIZE/BSIZE)) - DISKS+1;
      break;
      default:
      printf("Invalid raid type\n");
      return -1;
  }
  copyout(myproc()->pagetable, (uint64)blkn, (char*)&k_blkn, 4);
    printf("RAID level: ");
    print_raid_type();
    printf("Disk count: %d\n", DISKS);
    printf("Disk size: %d\n", DISK_SIZE);
    printf("Block size: %d\n", BSIZE);
    printf("Block count: %d\n", k_blkn);
    printf("Disk statuses\n");
    for(int i = 0; i < DISKS; i++){
    printf("%d ", raid_state->disk_status[i]);
    }
    printf("\n");

return 5;
}

uint64
sys_destroy_raid(void)
{
    raid_state->initialized = 0;
    write_block(1, 0, (uchar*)raid_state);
    printf("RAID destroyed\n");
    return 0;
}