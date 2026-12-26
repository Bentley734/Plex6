// Offline tests against the production, HTTPS-only parser and state machine.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../link.c"
#define CHECK(q) do { if (!(q)) { fprintf(stderr,"Link test failed at %d\n",__LINE__); exit(1); } } while (0)
static value sample(const char *s) {
    const char *end=s+strlen(s);
    CHECK(skip_value(s,end,0)==end);
    return (value){s,end};
}
int main(void) {
    struct link_view v={0};
    struct pv_config out={0};
    CHECK(pin_response(sample("{\"id\":1,\"code\":\"12345\"}"),1)==-10);
    CHECK(pin_response(sample("{\"id\":1,\"code\":\"@234\"}"),1)==-10);
    CHECK(pin_response(sample("{\"id\":1,\"code\":\"A23G\",\"expiresIn\":0}"),1)==-10);
    CHECK(pin_response(sample("{\"id\":5678123456,\"code\":\"H1PX\",\"expiresIn\":900}"),1)==0);
    CHECK(!strcmp(job.pin,"5678123456") && job.lifetime==900);
    job.task=CREATE_PIN;
    consume(&v,&out,10);
    CHECK(v.phase==CODE && session.expires==900010 && !strcmp(v.code,"H1PX"));
    CHECK(pin_response(sample("{\"id\":2,\"authToken\":\"bad\"}"),0)==-10);
    CHECK(pin_response(sample("{\"authToken\":null,\"expiresIn\":0}"),0)==410);
    CHECK(pin_response(sample("{\"authToken\":null,\"expiresIn\":899}"),0)==0 && !job.secret[0]);
    job.task=POLL_PIN;
    consume(&v,&out,900010);
    CHECK(v.phase==ISSUE && !v.code[0]);
    link_new_code(&v);
    CHECK(v.phase==CREATING && !session.pin[0]);
    CHECK(pin_response(sample("{\"authToken\":\"a\\r\\nb\"}"),0)==-10);
    link_finish();
    CHECK(!parse_servers(sample("["
        "{\"provides\":\"server\",\"clientIdentifier\":\"x\",\"accessToken\":\"server1\",\"connections\":["
        "{\"uri\":\"http://plain.invalid/\"},{\"uri\":\"https://user@other.invalid/\"},"
        "{\"uri\":\"https://relay.invalid/\",\"relay\":true},"
        "{\"uri\":\"https://remote.invalid:32400\"},"
        "{\"uri\":\"https://near.invalid/\",\"local\":true},"
        "{\"uri\":\"https://near.invalid/?secret\"}]},"
        "{\"provides\":\"server,player\",\"clientIdentifier\":\"y\",\"accessToken\":\"server2\","
        "\"connections\":[{\"uri\":\"https://other.invalid\"}]}]")));
    CHECK(job.count==2 && job.servers[0].count==3);
    CHECK(!strcmp(job.servers[0].uri[0],"https://near.invalid"));
    CHECK(!strcmp(job.servers[0].uri[1],"https://remote.invalid:32400"));
    CHECK(!strcmp(job.servers[0].uri[2],"https://relay.invalid"));
    job.task=RESOURCES;
    consume(&v,&out,1);
    CHECK(v.phase==PICK && v.count==2);
    strcpy(session.saved,"y");
    consume(&v,&out,1);
    CHECK(v.phase==CONNECTING && v.choice==1);
    session.choose=1;
    consume(&v,&out,1);
    CHECK(v.phase==PICK && v.choice==1);
    link_cancel(&v);
    CHECK(!session.choices[0].token[0]);
    link_finish();
    puts("PIN validation, expiry, HTTPS filtering, connection order and server choice passed.");
    return 0;
}
