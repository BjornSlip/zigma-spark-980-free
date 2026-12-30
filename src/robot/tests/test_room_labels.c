#define main agent_program_main
#include "../src/zigma_agent.c"
#undef main
#include <assert.h>
static cJSON *doc(void) {
    return strict_json("{\"available\":true,\"map_context\":{\"map_id\":\"16\",\"room_signature\":\"a\"},\"rooms\":[{\"room_id\":1},{\"room_id\":2}]}");
}
static cJSON *input(const char *label) {
    cJSON *o = cJSON_CreateObject(); setnum(o,"room_id",1);setstr(o,"label",label);
    cJSON *d=doc();cJSON_AddItemToObject(o,"map_context",cJSON_Duplicate(get(d,"map_context"),1));cJSON_Delete(d);return o;
}
int main(void) {
    char folder[]="/tmp/zigma-room-labels.XXXXXX";assert(mkdtemp(folder));
    snprintf(data_dir,sizeof data_dir,"%s",folder);state=cJSON_CreateObject();
    cJSON *d=doc(),*i=input("Cocina");char error[256];
    assert(rooms_label_update(d,i,error,sizeof error)==200);
    rooms_apply_labels(d);assert(!strcmp(str(cJSON_GetArrayItem(get(d,"rooms"),0),"label",""),"Cocina"));
    // Another browser / agent restart sees the persisted name.
    char file[1024];snprintf(file,sizeof file,"%s/state.json",folder);char *raw=read_file(file,65536);assert(raw);
    cJSON_Delete(state);state=strict_json(raw);free(raw);assert(state);
    cJSON_Delete(d);d=doc();rooms_apply_labels(d);assert(!strcmp(str(cJSON_GetArrayItem(get(d,"rooms"),0),"label",""),"Cocina"));
    cJSON_Delete(i);i=input("");assert(rooms_label_update(d,i,error,sizeof error)==200);
    assert(!get(get(get(state,"room_labels"),"names"),"1"));
    cJSON_Delete(i);i=input("bad\nname");assert(rooms_label_update(d,i,error,sizeof error)==400);
    cJSON_Delete(i);i=input("A");setnum(i,"room_id",3);assert(rooms_label_update(d,i,error,sizeof error)==409);
    setnum(i,"room_id",1);setstr(get(i,"map_context"),"room_signature","old");assert(rooms_label_update(d,i,error,sizeof error)==409);
    cJSON_Delete(i);i=input("Salón");assert(rooms_label_update(d,i,error,sizeof error)==200);
    // Failed persistence must restore the previous name.
    snprintf(data_dir,sizeof data_dir,"%s/missing",folder);setstr(i,"label","Lost");assert(rooms_label_update(d,i,error,sizeof error)==500);
    assert(!strcmp(str(get(get(state,"room_labels"),"names"),"1",""),"Salón"));snprintf(data_dir,sizeof data_dir,"%s",folder);
    // Geometry/signature/size changes do not affect the number-to-name relation.
    setstr(get(d,"map_context"),"room_signature","split");setnum(get(d,"map_context"),"width",999);
    rooms_apply_labels(d);assert(!strcmp(str(cJSON_GetArrayItem(get(d,"rooms"),0),"label",""),"Salón"));
    cJSON *names=get(get(state,"room_labels"),"names");setstr(names,"2","Kitchen");setstr(names,"3","Gone");assert(save_state());
    // RC02's old context may contain geometry. Preserve its names when upgrading.
    setstr(get(get(state,"room_labels"),"context"),"room_signature","legacy");
    rooms_apply_labels(d);assert(!strcmp(str(names,"1",""),"Salón"));assert(!strcmp(str(names,"2",""),"Kitchen"));assert(!get(names,"3"));
    // Removing number 1 removes only its name, permanently, while number 2 survives.
    cJSON_DeleteItemFromArray(get(d,"rooms"),0);rooms_apply_labels(d);assert(!get(names,"1"));assert(!strcmp(str(names,"2",""),"Kitchen"));
    raw=read_file(file,65536);assert(raw);cJSON_Delete(state);state=strict_json(raw);free(raw);assert(state);
    names=get(get(state,"room_labels"),"names");assert(!get(names,"1"));assert(!strcmp(str(names,"2",""),"Kitchen"));
    cJSON *reused=cJSON_CreateObject();setnum(reused,"room_id",1);cJSON_AddItemToArray(get(d,"rooms"),reused);rooms_apply_labels(d);assert(!get(reused,"label"));
    // A different map is a new naming scope even with the same room numbers.
    setstr(get(d,"map_context"),"map_id","17");rooms_apply_labels(d);assert(!get(state,"room_labels"));
    cJSON_Delete(d);d=doc();setstr(i,"label","Restored");assert(rooms_label_update(d,i,error,sizeof error)==200);
    cJSON *reset=cJSON_AddObjectToObject(state,"map_reset_pending");setnum(reset,"at",123);setstr(reset,"operation_uid","restore-1");
    rooms_apply_labels(d);assert(!get(state,"room_labels"));
    cJSON_Delete(d);cJSON_Delete(i);cJSON_Delete(state);state=cJSON_CreateObject();
    // Exercise the real destructive-command path with a harmless fake helper.
    char helper[1024],calls[1024];snprintf(helper,sizeof helper,"%s/helper",folder);snprintf(calls,sizeof calls,"%s/calls",folder);
    FILE *f=fopen(helper,"w");assert(f);fprintf(f,"#!/bin/sh\ngrep -q clear_unconfirmed '%s/state.json' || exit 1\nprintf 'called\\n' >> '%s/calls'\n",folder,folder);assert(!fclose(f));assert(!chmod(helper,0700));zones_bin=helper;
    i=input("");
    d=doc();setbool(d,"editable",true);setbool(d,"clear_available",true);setstr(d,"map_id","16");setstr(d,"signature","a");
    assert(!issue_rooms_document("room_clear",i,cJSON_Duplicate(d,1),error,sizeof error));assert(access(calls,F_OK));
    setbool(i,"confirm",true);setbool(d,"clear_available",false);
    assert(!issue_rooms_document("room_clear",i,cJSON_Duplicate(d,1),error,sizeof error));assert(access(calls,F_OK));
    setbool(d,"clear_available",true);setbool(d,"editable",false);
    assert(!issue_rooms_document("room_clear",i,cJSON_Duplicate(d,1),error,sizeof error));assert(access(calls,F_OK));setbool(d,"editable",true);
    assert(issue_rooms_document("room_clear",i,cJSON_Duplicate(d,1),error,sizeof error));assert(!access(calls,F_OK));
    assert(!issue_rooms_document("room_clear",i,cJSON_Duplicate(d,1),error,sizeof error));
    raw=read_file(calls,1024);assert(raw&&!strcmp(raw,"called\n"));free(raw);
    cJSON_Delete(d);cJSON_Delete(i);cJSON_Delete(state);unlink(calls);unlink(helper);unlink(file);rmdir(folder);
    puts("Room labels PASS: persistence, number-only names, removed/reused IDs, legacy context, map/restore reset and save rollback");return 0;
}
