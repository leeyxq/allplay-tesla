#define _GNU_SOURCE
#include "usb_logs.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
int main(void) {
    char path[]="/tmp/carplay-logs-XXXXXX";
    assert(mkdtemp(path) && !chdir(path));
    assert(!mkdir("tmp",0700) && !mkdir("tmp/allplay-tesla",0700) && !mkdir("volume",0700));
    int root=open(".", O_RDONLY | O_DIRECTORY), disk=open("volume",O_RDONLY | O_DIRECTORY);
    assert(root>=0 && disk>=0);
    FILE *f=fopen("tmp/allplay-tesla/rootd.log","w");
    assert(f && fputs("one",f)>=0 && !fflush(f));
    assert(!symlink("rootd.log","tmp/allplay-tesla/alias.log"));
    usb_logs(root,disk);
    assert(fputs("two",f)>=0 && !fclose(f));
    usb_logs(root,disk);
    assert(access("volume/allplay-debug/logs/alias.log",F_OK)!=0);
    FILE *r=fopen("volume/allplay-debug/logs/rootd.log","r");
    char buf[8]={0};
    assert(r && fread(buf,1,sizeof buf,r)==6 && !strcmp(buf,"onetwo"));
    fclose(r);
    close(root);
    close(disk);
    return 0;
}
