#include "kernel/types.h"
#include "user/user.h"

int main(int argc, char **argv){
    if(argc != 2){
        printf("Usage: raid_init <RAID_type>\n");
return 1;
    }
    int type = atoi(argv[1]);
    init_raid(type);
}