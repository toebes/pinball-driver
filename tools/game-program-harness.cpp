#include "game_program.h"
#include <cJSON.h>
#include <fstream>
#include <sstream>
#include <iostream>
#include <cstring>

static std::string read_file(const char *path)
{
    std::ifstream file(path);std::ostringstream out;out<<file.rdbuf();return out.str();
}
int main(int argc,char **argv)
{
    if(argc!=3)return 2;
    GameProgram game;
    cJSON *output=cJSON_CreateObject(),*snapshots=cJSON_AddArrayToObject(output,"snapshots");
    cJSON *colors=cJSON_AddArrayToObject(output,"colors");
    const std::string source=read_file(argv[1]);
    game.load(source.c_str());
    if(game.error.empty())game.initialize();
    const std::string commands=read_file(argv[2]);
    cJSON *actions=cJSON_Parse(commands.c_str());
    auto snapshot=[&]() {
        cJSON *state=cJSON_CreateObject();
        for(const auto &object:game.objects) {
            if(object.counter)cJSON_AddNumberToObject(state,object.name.c_str(),object.value);
            else cJSON_AddBoolToObject(state,object.name.c_str(),object.value!=0);
        }
        cJSON_AddItemToArray(snapshots,state);
    };
    snapshot();
    for(cJSON *action=actions ? actions->child:nullptr;action && game.error.empty();action=action->next) {
        const char *type=cJSON_GetArrayItem(action,0)->valuestring;
        if(strcmp(type,"start")==0)game.start();
        else if(strcmp(type,"done")==0)game.done();
        else if(strcmp(type,"color")==0) {
            const int object=game.object_index(cJSON_GetArrayItem(action,1)->valuestring);
            for(const auto &binding:game.hardware)if(binding.object==object && binding.led)
                cJSON_AddItemToArray(colors,cJSON_CreateNumber(game.color(binding)));
        }
        else if(strcmp(type,"tick")==0)game.tick(cJSON_GetArrayItem(action,1)->valuedouble);
        else if(strcmp(type,"arrival")==0) {
            const char *name=cJSON_GetArrayItem(action,1)->valuestring;
            const int object=game.object_index(name);
            const cJSON *port=cJSON_GetArrayItem(action,2);
            if(cJSON_IsNumber(port))game.arrival(port->valueint);
            else for(const auto &binding:game.hardware)if(binding.object==object && binding.sensor){game.arrival(binding.port);break;}
        }
        snapshot();
    }
    cJSON_AddStringToObject(output,"error",game.error.c_str());
    char *json=cJSON_PrintUnformatted(output);std::cout<<json;
    cJSON_free(json);cJSON_Delete(output);cJSON_Delete(actions);
    return 0;
}
