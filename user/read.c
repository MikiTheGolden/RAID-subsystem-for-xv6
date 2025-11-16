#include "kernel/types.h"
#include "user/user.h"

int main(int argc, const char **argv){
    if (argc != 2){
        printf("Usage: read <block number>\n");
        return 1;
    }
    int blk_num = atoi(argv[1]);
    uchar* data = malloc(1024);
    read_raid(blk_num, data);
    printf("Data: %s\n", data);

}
