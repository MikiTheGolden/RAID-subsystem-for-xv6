#include "kernel/types.h"
#include "user/user.h"

int main(int argc, char **argv){
    uint* dummy = malloc(sizeof (uint*));
    info_raid(dummy, dummy, dummy);
}