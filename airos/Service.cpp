#include "Engine.h"
#include <Json.h>
void Service::MessageReceived(BMessage* m)
{
    if (m->what != Request)
        return BLooper::MessageReceived(m);
    auto op = m->GetString("op", "");
    char* json = sg_call(m->GetBool("profile", false) ? "begin_profile" : op, m->GetString("arg", ""), m->GetString("callback", ""), m->GetString("secret", ""));
    BMessage reply;
    if (BPrivate::BJson::Parse(json, reply) != B_OK)
        reply.SetString("error", "Could not read the response.");
    sg_free(json);
    reply.what = Response;
    reply.SetString("op", op);
    reply.SetInt32("serial", m->GetInt32("serial", 0));
    target.SendMessage(&reply, (BHandler*)nullptr, 1000000);
}
