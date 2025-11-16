#include "kernel/types.h"
#include "user/user.h"

int main (int argc, char *argv[]) {
    if(argc != 2){
        printf("Usage: repair <Disk_num>\n");
        return 1;
    }

    disk_repaired_raid(atoi(argv[1]));
}