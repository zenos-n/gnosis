/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "browser.hpp"
#include <adwaita.h>
#include <dlfcn.h>
#include <unistd.h>
#include <cstring>
static std::shared_ptr<GnosisBrave::Page> page;
static gint64 started, clicked;
static int scenario, completed, begun;
static bool busy, feedback;

static const char* cases[]={"same", "cross", "redirect", "blank", "iframe", "blob", "public"};
static void fail(const char* message){g_printerr("DOWNLOAD_FAIL scenario=%s %s\n",cases[scenario],message);_exit(77);}
static void visible_feedback(){if(!clicked||feedback)return;feedback=true;auto ms=(g_get_monotonic_time()-clicked)/1000.;g_print("DOWNLOAD_FEEDBACK %s %.1fms\n",cases[scenario],ms);if(ms>=400)fail("visible feedback exceeded 400ms");}
static GtkWidget* find(GtkWidget*w){if(!strcmp(G_OBJECT_TYPE_NAME(w),"GnosisCompositorView"))return w;for(auto*c=gtk_widget_get_first_child(w);c;c=gtk_widget_get_next_sibling(c))if(auto*r=find(c))return r;return nullptr;}
static gboolean tick(gpointer){
 if(g_get_monotonic_time()-started>45*G_USEC_PER_SEC)fail("timeout");
 if(clicked&&!feedback&&g_get_monotonic_time()-clicked>=400000)fail("no visible feedback within 400ms");
 if(busy||page->loading)return G_SOURCE_CONTINUE;
 if(completed==scenario+1){
  if(++scenario==(g_getenv("GNOSIS_PUBLIC_DOWNLOAD")?7:6)){g_print("DOWNLOAD_PASS same/cross-origin, redirect, new tab, iframe and blob\n");page.reset();g_action_group_activate_action(G_ACTION_GROUP(g_application_get_default()),"quit",nullptr);return G_SOURCE_REMOVE;}
 }
 if(begun>scenario)return G_SOURCE_CONTINUE;
 busy=true;feedback=false;begun=scenario+1;clicked=g_get_monotonic_time();
 auto js="document.getElementById('"+std::string(cases[scenario])+"').click()";
 page->command("Runtime.evaluate","{\"expression\":"+GnosisBrave::quote(js)+",\"userGesture\":true}",[](JsonObject*r,const std::string&e){busy=false;if(!r||!e.empty()||json_object_has_member(r,"exceptionDetails"))fail("click failed");});
 return G_SOURCE_CONTINUE;
}
static gboolean start(gpointer){
 auto*a=g_application_get_default();if(!a)return G_SOURCE_CONTINUE;
 auto*w=gtk_application_get_active_window(GTK_APPLICATION(a));if(!w)return G_SOURCE_CONTINUE;
 auto embed=reinterpret_cast<void*(*)(void*)>(dlsym(RTLD_DEFAULT,"ephy_window_get_active_embed"))(w);if(!embed)return G_SOURCE_CONTINUE;
 auto view=reinterpret_cast<GtkWidget*(*)(void*)>(dlsym(RTLD_DEFAULT,"ephy_embed_get_web_view"))(embed);if(!find(view))return G_SOURCE_CONTINUE;
 page=reinterpret_cast<std::shared_ptr<GnosisBrave::Page>(*)(void*)>(dlsym(RTLD_DEFAULT,"_Z27ephy_engine_view_brave_pageP15_EphyEngineView"))(view);if(!page||page->loading)return G_SOURCE_CONTINUE;
 auto changed=page->changed;page->changed=[changed]{if(changed)changed();if(page->loading)visible_feedback();};
 auto popup=page->create_popup;page->create_popup=[popup](const std::string&uri){auto child=popup?popup(uri):nullptr;if(child)visible_feedback();return child;};
 GObject*s=nullptr;g_object_get(view,"network-session",&s,nullptr);if(!s)fail("missing view session");
 g_signal_connect(s,"download-started",G_CALLBACK(+[](GObject*,GObject*d,gpointer){
  visible_feedback();auto ms=(g_get_monotonic_time()-clicked)/1000.;g_print("DOWNLOAD_STARTED %s %.1fms\n",cases[scenario],ms);
  g_signal_handlers_block_matched(d,G_SIGNAL_MATCH_ID,g_signal_lookup("decide-destination",G_OBJECT_TYPE(d)),0,nullptr,nullptr,nullptr);
  g_signal_connect(d,"decide-destination",G_CALLBACK(+[](GObject*d,const char*,gpointer)->gboolean{
   auto path=std::string(g_getenv("HOME"))+"/download-"+cases[scenario];
   reinterpret_cast<void(*)(GObject*,const char*)>(dlsym(RTLD_DEFAULT,"ephy_engine_download_set_destination"))(d,path.c_str());return TRUE;
  }),nullptr);
  g_signal_connect(d,"failed",G_CALLBACK(+[](GObject*,GError*e,gpointer){fail(e->message);}),nullptr);
  g_signal_connect(d,"finished",G_CALLBACK(+[](GObject*,gpointer){
   auto path=std::string(g_getenv("HOME"))+"/download-"+cases[scenario];char*bytes=nullptr;gsize size=0;
   if(!g_file_get_contents(path.c_str(),&bytes,&size,nullptr))fail("missing file");
   bool valid=scenario==6 ? size>4 && !memcmp(bytes,"PK",2) : std::string(bytes,size)=="gnosis-download-fixture";
   if(!valid)fail("wrong bytes");g_print("DOWNLOAD_BYTES %s %zu\n",cases[scenario],size);g_free(bytes);++completed;
  }),nullptr);
 }),nullptr);
 g_object_unref(s);started=g_get_monotonic_time();g_timeout_add(20,tick,nullptr);return G_SOURCE_REMOVE;
}
__attribute__((constructor))static void setup(){char exe[2048];auto n=readlink("/proc/self/exe",exe,sizeof(exe)-1);if(n<0)return;exe[n]=0;if(strstr(exe,"/.gnosis-wrapped"))g_timeout_add_seconds(3,start,nullptr);}
