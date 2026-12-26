// Optional public Plex PIN smoke test, intentionally separate from offline tests.
// Uses a disposable client ID, never prints a PIN, and never persists any result.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../link.c"
#include <objbase.h>
static char device[33];
const char *tv_client_id(void) { return device; }
int main(void) {
    GUID g;
    if(FAILED(CoCreateGuid(&g))) return 2;
    for(int i=0;i<16;i++) snprintf(device+i*2,3,"%02x",((unsigned char *)&g)[i]);
    job.task=CREATE_PIN;
    worker(NULL);
    int rc=job.status;
    printf("Create PIN result %d, code length %zu, lifetime %u seconds\n",
           rc,strlen(job.code),job.lifetime);
    if (!rc) {
        Sleep(1100);
        job.task=POLL_PIN;
        worker(NULL);
        rc=job.status;
        printf("Single status check result %d, unclaimed %s\n",rc,job.secret[0]?"no":"yes");
    }
    link_finish();
    return !!rc;
}
