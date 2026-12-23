#include "game_program.h"
#include "game_colors.h"
#include <cJSON.h>
#include <algorithm>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
constexpr int64_t GameProgram::max_integer;

namespace {
std::string lower(std::string text)
{
    for (char &c : text) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return text;
}
bool identifier(const std::string &text)
{
    if (text.empty() || text.size()>64 || !(isalpha(static_cast<unsigned char>(text[0])) || text[0] == '_')) return false;
    for (unsigned char c : text) if (!(isalnum(c) || c == '_')) return false;
    const std::string key = lower(text);
    return key != "if" && key != "else" && key != "on" && key != "off";
}
int64_t power10(unsigned digits)
{
    int64_t value = 1;
    while (digits--) value *= 10;
    return value;
}
int64_t extract(int64_t value, unsigned first, unsigned last)
{
    return value / power10(first - 1) % power10(last - first + 1);
}
const char *string_field(const cJSON *object, const char *name)
{
    const cJSON *field = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsString(field) ? field->valuestring : "";
}
bool duplicate_keys(const cJSON *value, unsigned depth = 0)
{
    if (depth > 32) return true;
    for (const cJSON *entry = value->child; entry; entry = entry->next) {
        if (cJSON_IsObject(value)) {
            for (const cJSON *other = value->child; other != entry; other = other->next)
                if (strcmp(entry->string, other->string) == 0) return true;
        }
        if (duplicate_keys(entry, depth + 1)) return true;
    }
    return false;
}
}

bool game_parse_color(const std::string &source, uint32_t &rgb)
{
    std::string text;
    for (unsigned char c : source) if (!isspace(c)) text += static_cast<char>(tolower(c));
    if ((text.size() == 4 || text.size() == 7) && text[0] == '#') {
        for (size_t i = 1; i < text.size(); ++i) if (!isxdigit(static_cast<unsigned char>(text[i]))) return false;
        rgb = strtoul(text.c_str() + 1, nullptr, 16);
        if (text.size() == 4) rgb = ((rgb & 0xF00) << 8) | ((rgb & 0xF00) << 4) |
            ((rgb & 0xF0) << 4) | (rgb & 0xF0) | ((rgb & 0xF) << 4) | (rgb & 0xF);
        return true;
    }
    int red, green, blue, used = 0;
    if (sscanf(text.c_str(), "rgb(%d,%d,%d)%n", &red, &green, &blue, &used) == 3 &&
        used == static_cast<int>(text.size()) && red >= 0 && red <= 255 &&
        green >= 0 && green <= 255 && blue >= 0 && blue <= 255) {
        rgb = (red << 16) | (green << 8) | blue;
        return true;
    }
    for (const auto &color : game_named_colors) if (text == color.name) { rgb = color.rgb; return true; }
    return false;
}

class GameParser {
public:
    GameParser(GameProgram &program, const char *source) : program(program), source(source) { next(); }
    int parse()
    {
        GameProgram::Node group; group.kind = GameProgram::Group;
        while (!token.empty() && program.error.empty()) group.children.push_back(statement(0));
        return append(group);
    }
private:
    GameProgram &program;
    std::string source, token;
    size_t position = 0;
    int append(const GameProgram::Node &node)
    {
        if (program.nodes.size() >= 2048) { program.fail("Program exceeds 2048 syntax nodes"); return 0; }
        program.nodes.push_back(node);
        return program.nodes.size() - 1;
    }
    void next()
    {
        while (position < source.size() && isspace(static_cast<unsigned char>(source[position]))) ++position;
        const size_t start = position;
        if (position < source.size()) {
            const unsigned char c = source[position++];
            if (c == '"') {
                while (position < source.size()) {
                    const char current = source[position++];
                    if (current == '\\' && position < source.size()) ++position;
                    else if (current == '"') break;
                }
            } else if (isalnum(c) || c == '_' || c == '-') {
                while (position < source.size() && (isalnum(static_cast<unsigned char>(source[position])) || source[position] == '_')) ++position;
            }
        }
        token = source.substr(start, position - start);
    }
    void take(const char *expected)
    {
        if (token != expected) program.fail(std::string("Expected '") + expected + "' near character " + std::to_string(position));
        next();
    }
    int expression(unsigned depth)
    {
        using P = GameProgram;
        P::Node node;
        if (depth > 16 || token.empty()) { program.fail("Missing or overly nested expression"); node.kind=P::Number; return append(node); }
        const std::string first = token, key = lower(first);
        next();
        if (first[0] == '"') {
            cJSON *value = cJSON_Parse(first.c_str());
            node.kind = P::Text;
            if (!cJSON_IsString(value)) program.fail("Invalid string literal");
            else {node.text = value->valuestring;if(node.text.size()>128)program.fail("String literal exceeds 128 bytes");}
            cJSON_Delete(value);
        } else if (key == "on" || key == "off") {
            node.kind = P::Boolean; node.number = key == "on";
        } else if (isdigit(static_cast<unsigned char>(first[0])) || first[0] == '-') {
            char *end;
            node.kind = P::Number; node.number = strtoll(first.c_str(), &end, 10);
            if (*end || node.number < -P::max_integer || node.number > P::max_integer) program.fail("Invalid safe integer");
        } else {
            if (!identifier(first)) program.fail("Invalid identifier: " + first);
            node.kind = P::Reference; node.text = first;
            if (token == ".") {
                next(); node.object = first; node.text = lower(token)=="activate" ? "Run" : token;
                if (token.empty()) program.fail("Missing method name");
                next();
                if (token != "(") program.fail("Expected method argument list");
            }
            if (token == "(") {
                node.kind = P::Call; next();
                if (token != ")") {
                    node.children.push_back(expression(depth + 1));
                    while (token == "," && program.error.empty()) { next(); node.children.push_back(expression(depth + 1)); }
                }
                take(")");
            }
        }
        return append(node);
    }
    int statement(unsigned depth)
    {
        using P = GameProgram;
        P::Node node;
        if (depth > 16) { program.fail("Statement nesting exceeds 16"); node.kind=P::Group; return append(node); }
        if (token == "{") {
            node.kind=P::Group; next();
            while (!token.empty() && token != "}" && program.error.empty()) node.children.push_back(statement(depth + 1));
            take("}");
        } else if (lower(token) == "if") {
            node.kind=P::Conditional; next();
            node.children.push_back(expression(0));
            node.children.push_back(statement(depth + 1));
            if (lower(token) == "else") { next(); node.children.push_back(statement(depth + 1)); }
        } else {
            node.kind=P::Action;
            const int call = expression(0);
            if (program.nodes[call].kind != P::Call) program.fail("Expected a method/function statement");
            node.children.push_back(call); take(";");
        }
        return append(node);
    }
};

bool GameProgram::fail(const std::string &message)
{
    if (error.empty()) error = message;
    return false;
}
bool GameProgram::step()
{
    return error.empty() && (--budget >= 0 || fail("Execution limit reached"));
}
int GameProgram::object_index(const std::string &name) const
{
    const std::string key = lower(name);
    for (size_t i=0; i<objects.size(); ++i) if (lower(objects[i].name)==key) return i;
    return -1;
}
int GameProgram::handler_index(const std::string &name, bool rollover) const
{
    const std::string key=lower(rollover ? name : "on-"+name);
    for (size_t i=0; i<handlers.size(); ++i)
        if (handlers[i].rollover==rollover && lower(handlers[i].name)==key) return i;
    return -1;
}

bool GameProgram::load(const char *json)
{
    if (!json || strlen(json) > 32768) return fail("Game JSON limit is 32 KiB");
    if (strstr(json,"\\u0000")) return fail("NUL characters are not supported in game definitions");
    unsigned json_depth=0;bool quoted=false;
    for (const char *p=json;*p;++p) {
        if (quoted && *p=='\\' && p[1]) {++p;continue;}
        if (*p=='"') quoted=!quoted;
        else if (!quoted && (*p=='{' || *p=='[')) {if(++json_depth>16)return fail("JSON nesting exceeds 16");}
        else if (!quoted && (*p=='}' || *p==']') && json_depth) --json_depth;
    }
    cJSON *root = cJSON_ParseWithOpts(json, nullptr, true);
    if (!cJSON_IsObject(root)) { cJSON_Delete(root); return fail("Invalid game JSON object"); }
    if (duplicate_keys(root)) fail("Duplicate JSON keys or excessive nesting");
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root,"formatVersion");
    name = string_field(root,"name");
    if (name.empty() || name.size()>128 || !cJSON_IsNumber(version) || version->valuedouble!=1) fail("Expected a game name and formatVersion 1");
    for (const char *group : {"Counters","Indicators","Rollovers"}) {
        const cJSON *items=cJSON_GetObjectItemCaseSensitive(root,group);
        const bool rollover=strcmp(group,"Rollovers")==0;
        if (items && !(rollover ? cJSON_IsObject(items) : cJSON_IsArray(items))) fail(std::string("Invalid ")+group);
        for (const cJSON *item=items ? items->child : nullptr; item && error.empty(); item=item->next) {
            const std::string object_name=rollover ? item->string : cJSON_IsString(item) ? item->valuestring : "";
            if (!identifier(object_name) || object_index(object_name)>=0 || objects.size()>=96) { fail("Invalid, duplicate or excessive object declarations"); break; }
            Object object; object.name=object_name; object.counter=strcmp(group,"Counters")==0; objects.push_back(object);
        }
    }
    for (const char *group : {"Rollovers","Behaviors"}) {
        const cJSON *items=cJSON_GetObjectItemCaseSensitive(root,group);
        const bool rollover=strcmp(group,"Rollovers")==0;
        if (items && !cJSON_IsObject(items)) fail(std::string("Invalid ")+group);
        for (const cJSON *item=items ? items->child : nullptr; item && error.empty(); item=item->next) {
            if (!cJSON_IsString(item) || !item->string[0] || strlen(item->string)>128 || handlers.size()>=96) { fail("Invalid or excessive handlers"); break; }
            for (const auto &handler:handlers) if (handler.rollover==rollover && lower(handler.name)==lower(item->string)) fail("Duplicate handler name");
            GameParser parser(*this,item->valuestring);
            Handler handler; handler.name=item->string; handler.rollover=rollover; handler.body=parser.parse(); handlers.push_back(handler);
        }
    }
    const cJSON *bindings=cJSON_GetObjectItemCaseSensitive(root,"bindings");
    if (bindings && !cJSON_IsObject(bindings)) fail("bindings must be an object");
    for (const char *type : {"hardware","display","actions"}) {
        const cJSON *items=cJSON_GetObjectItemCaseSensitive(bindings,type);
        if (items && !cJSON_IsArray(items)) fail(std::string("Invalid bindings.")+type);
        for (const cJSON *item=items ? items->child : nullptr; item && error.empty(); item=item->next) {
            if (!cJSON_IsObject(item)) { fail("Invalid binding entry"); break; }
            if (strcmp(type,"hardware")==0) {
                const cJSON *port=cJSON_GetObjectItemCaseSensitive(item,"port");
                const std::string kind=string_field(item,"kind");
                const int object=object_index(string_field(item,"name"));
                if (!cJSON_IsNumber(port) || port->valuedouble<0 || port->valuedouble>=24 || floor(port->valuedouble)!=port->valuedouble ||
                    object<0 || objects[object].counter || (kind!="sensor" && kind!="sensorLed" && kind!="led")) { fail("Invalid hardware binding (ports are 0-23)"); break; }
                Binding binding; binding.port=port->valueint; binding.object=object; binding.sensor=kind!="led"; binding.led=kind!="sensor";
                const std::string activation=string_field(item,"activation");
                if ((!activation.empty() && activation!="ballArrival") || (binding.sensor && handler_index(objects[object].name,true)<0)) fail("Sensor binding must reference a rollover with ballArrival activation");
                for (const auto &previous:hardware) if (previous.port==binding.port) fail("Duplicate physical port");
                const cJSON *modes=cJSON_GetObjectItemCaseSensitive(item,"modes");
                if (modes && (!cJSON_IsObject(modes) || !binding.led)) fail("Invalid appearances mapping");
                for (const cJSON *mode=modes ? modes->child : nullptr; mode && error.empty(); mode=mode->next) {
                    uint32_t rgb;
                    if (!cJSON_IsString(mode) || !game_parse_color(mode->valuestring,rgb)) { fail("Appearance must be a CSS name, #RGB, #RRGGBB or rgb(r,g,b)"); break; }
                    for (const auto &previous:binding.appearances) if (lower(previous.name)==lower(mode->string)) fail("Duplicate appearance name");
                    Appearance appearance; appearance.name=mode->string; appearance.rgb=rgb; binding.appearances.push_back(appearance);
                }
                hardware.push_back(binding);
            } else if (strcmp(type,"display")==0) {
                Display display; display.element=string_field(item,"element"); display.object=object_index(string_field(item,"object"));
                if (display.object<0 || (display.element!="score" && display.element!="credits" && display.element!="ballNumber" && display.element!="bonusDoubler" && display.element!="bonus" && display.element!="matchValue" && display.element!="shootAgain")) fail("Invalid touchscreen binding");
                for (const auto &previous:displays) if (previous.element==display.element) fail("Duplicate touchscreen element");
                displays.push_back(display);
            } else {
                const std::string enabled=string_field(item,"enabledWhen");
                if (std::string(string_field(item,"element"))!="startButton" || (!enabled.empty() && enabled!="gameInactive")) fail("Only the gameInactive startButton action is supported");
                start_behavior=string_field(item,"activate");
            }
        }
    }
    if (object_index("GameActive")<0 || objects[object_index("GameActive")].counter || handler_index(start_behavior,false)<0) fail("A GameActive indicator and Start behavior are required");
    if (error.empty()) for (const auto &handler:handlers) if (!validate_node(handler.body)) break;
    cJSON_Delete(root);
    return error.empty();
}

bool GameProgram::validate_node(int index, unsigned depth)
{
    if (depth>64) return fail("Expression nesting limit exceeded");
    const Node &node=nodes[index];
    for (int child:node.children) if (!validate_node(child,depth+1)) return false;
    auto type = [&](int child) {
        const Node &value=nodes[child];
        if (value.kind!=Call) return value.kind;
        const std::string method=lower(value.text);
        return method=="equals" ? Boolean : (method=="random" || method=="getdigits" || method=="get") ? Number : Call;
    };
    if (node.kind==Conditional && type(node.children[0])!=Boolean) return fail("If requires a boolean condition");
    if (node.kind!=Call) return true;
    const std::string method=lower(node.text);
    const size_t count=node.children.size();
    const int object=object_index(node.object);
    size_t minimum=0,maximum=0;
    bool string_first=false;
    if (node.object.empty()) {
        if (method!="random") return fail("Unsupported function: "+node.text);
        minimum=maximum=2;
    } else if (method=="run") {
        if (handler_index(node.object,false)<0) return fail("Unknown behavior: "+node.object);
    } else {
        if (object<0) return fail("Unknown object: "+node.object);
        if (method=="equals") minimum=maximum=1;
        else if (!objects[object].counter) {
            if (method=="show") { minimum=maximum=1; string_first=true; }
            else if (method!="on" && method!="off") return fail("Unsupported indicator method: "+node.text);
        } else {
            if (method=="get") minimum=maximum=0;
            else if (method=="set" || method=="add" || method=="limitto" || method=="setminmatch" || method=="addmatchvalue") minimum=maximum=1;
            else if (method=="getdigits" || method=="setmatchdigits") minimum=maximum=2;
            else if (method=="setmatch") { minimum=maximum=1; string_first=true; }
            else if (method=="addbonus") { minimum=1; maximum=4; string_first=true; }
            else return fail("Unsupported counter method: "+node.text);
        }
    }
    if (count<minimum || count>maximum) return fail("Wrong argument count for "+node.text);
    for (size_t i=0;i<count;++i) {
        const Kind actual=type(node.children[i]);
        if (i==0 && string_first) {
            if (actual!=Text && actual!=Reference) return fail(node.text+" requires a name/string argument");
        } else if (method=="equals" && object>=0 && !objects[object].counter) {
            if (actual!=Boolean) return fail("Indicator.Equals requires On or Off");
        } else if (actual!=Number) return fail(node.text+" requires integer arguments");
    }
    if (method=="setmatch" && handler_index(nodes[node.children[0]].text,false)<0) return fail("Unknown replay behavior");
    if (method=="addbonus") {
        const int target=object_index(nodes[node.children[0]].text);
        if (target<0 || !objects[target].counter || target==object) return fail("AddBonus requires a different counter destination");
    }
    return true;
}

GameProgram::Value GameProgram::evaluate(int index, unsigned depth)
{
    Value result;
    if (!step() || depth>32) { if(depth>32)fail("Expression/callback recursion limit"); return result; }
    const Node &node=nodes[index];
    if (node.kind!=Call) { result.kind=node.kind;result.number=node.number;result.text=node.text;return result; }
    std::vector<Value> args;
    for (int child:node.children) args.push_back(evaluate(child,depth+1));
    if (!error.empty()) return result;
    const std::string method=lower(node.text);
    const int object=object_index(node.object);
    if (node.object.empty()) {
        if (args[0].number>args[1].number) {fail("Random minimum exceeds maximum");return result;}
        const uint64_t bits=random_bits ? random_bits() : 0;
        result.number=args[0].number+static_cast<int64_t>(bits%static_cast<uint64_t>(args[1].number-args[0].number+1));
        return result;
    }
    if (method=="run") {
        const int handler=handler_index(node.object,false);
        if (immediate_depth) run_immediate(node.object);
        else push_body(handlers[handler].body);
        return result;
    }
    Object &value=objects[object];
    if (method=="equals") {result.kind=Boolean;result.number=value.value==args[0].number;return result;}
    if (!value.counter) {
        const std::string mode=method=="show" ? args[0].text : method=="on" ? "On" : "Off";
        if (lower(mode)=="detected") {
            for (const auto &binding:hardware) {
                if (binding.object==object && binding.sensor && binding.led) {
                    // Keep the underlying mode and logical state intact for scoring.
                    if (active()) {
                        value.flashing=true;
                        value.flash_due=now+100U;
                    }
                    return result;
                }
            }
        }
        value.flashing=false;
        value.mode=mode;
        value.value=lower(value.mode)!="off";
        if (!value.value && lower(value.name)=="gameactive")
            for (auto &item:objects) item.flashing=false;
    } else if (method=="get") result.number=value.value;
    else if (method=="set") value.value=std::max<int64_t>(0,std::min(value.limit,args[0].number));
    else if (method=="limitto") {value.limit=std::max<int64_t>(0,args[0].number);value.value=std::min(value.value,value.limit);}
    else if (method=="add") add(object,args[0].number);
    else if (method=="getdigits" || method=="setmatchdigits") {
        const int64_t first=args[0].number,last=args[1].number;
        if (first<1 || last<first || last>15) {fail("Digit range must be 1-15 with start <= end");return result;}
        if (method=="getdigits") result.number=extract(value.value,first,last);
        else {value.match.first=first;value.match.last=last;value.match.values.clear();}
    } else if (method=="setminmatch") value.match.minimum=std::max<int64_t>(0,args[0].number);
    else if (method=="setmatch") value.match.callback=args[0].text;
    else if (method=="addmatchvalue") {
        const int64_t match=args[0].number;
        if (!value.match.first || match<0 || match>=power10(value.match.last-value.match.first+1)) fail("Replay value does not fit configured digits");
        else if (std::find(value.match.values.begin(),value.match.values.end(),match)==value.match.values.end()) value.match.values.push_back(match);
    } else if (method=="addbonus") {
        if (immediate_depth) {fail("Timed payouts are not allowed inside replay callbacks");return result;}
        if (value.value>0) {
            payout.active=true;payout.source=object;payout.destination=object_index(args[0].text);
            payout.step=args.size()>1 && args[1].number>0 ? args[1].number : 1000;
            const int64_t interval=args.size()>2 && args[2].number>0 ? args[2].number : 250;
            if (interval>3600000) {fail("Bonus interval exceeds one hour");return result;}
            payout.interval=interval;
            payout.multiplier=args.size()>3 && args[3].number>0 ? args[3].number : 1;
            payout.due=now+payout.interval;
        }
    }
    return result;
}

void GameProgram::push_body(int index)
{
    if (todo.size()>1024) {fail("Behavior recursion limit exceeded");return;}
    todo.push_back(index);
}
void GameProgram::execute(int index)
{
    if (!step()) return;
    const Node &node=nodes[index];
    if (node.kind==Group) for (auto i=node.children.rbegin();i!=node.children.rend();++i) push_body(*i);
    else if (node.kind==Action) evaluate(node.children[0]);
    else if (node.kind==Conditional) {
        const Value condition=evaluate(node.children[0]);
        if (condition.kind!=Boolean) {fail("If condition did not return a boolean");return;}
        if (condition.number) push_body(node.children[1]);
        else if (node.children.size()==3) push_body(node.children[2]);
    }
}
void GameProgram::drive()
{
    while (!todo.empty() && !payout.active && error.empty()) {
        const int index=todo.back();todo.pop_back();execute(index);
    }
    if (!error.empty()) {todo.clear();payout.active=false;}
}
void GameProgram::run_immediate(const std::string &behavior)
{
    const int handler=handler_index(behavior,false);
    if (handler<0 || !step()) return;
    if (++immediate_depth>16) {fail("Replay callback recursion limit");--immediate_depth;return;}
    std::vector<int> saved;
    const Payout saved_payout=payout;
    payout.active=false;
    saved.swap(todo);
    push_body(handlers[handler].body);
    drive();
    todo.swap(saved);
    payout=saved_payout;
    --immediate_depth;
}
void GameProgram::add(int object, int64_t amount)
{
    const Match match=objects[object].match;
    const int64_t increment=match.first ? power10(match.first-1) : std::max<int64_t>(1,llabs(amount));
    int64_t remaining=llabs(amount);
    while (remaining>0 && step()) {
        Object &value=objects[object];
        const int64_t before=value.value,delta=std::min(remaining,increment);
        const int64_t after=before+(amount<0 ? -delta : delta);
        if (after>max_integer || after<-max_integer) {fail("Counter exceeds safe integer range");return;}
        value.value=std::max<int64_t>(0,std::min(value.limit,after));
        remaining-=delta;
        if (amount>0 && match.first && value.value>=match.minimum) {
            const int64_t digits=extract(value.value,match.first,match.last);
            if (digits!=extract(before,match.first,match.last) &&
                std::find(match.values.begin(),match.values.end(),digits)!=match.values.end() && !match.callback.empty()) run_immediate(match.callback);
        }
    }
}
void GameProgram::pay(bool finish)
{
    if (!step()) return;
    const int64_t amount=finish ? objects[payout.source].value : std::min(objects[payout.source].value,payout.step);
    if (amount && payout.multiplier>max_integer/amount) {fail("Bonus payout exceeds safe integer range");return;}
    objects[payout.source].value-=amount;
    add(payout.destination,amount*payout.multiplier);
}
void GameProgram::finish_bonus()
{
    while (payout.active && error.empty() && step()) {
        pay(true);payout.active=false;drive();
    }
}
bool GameProgram::initialize()
{
    budget=10000;
    const int handler=handler_index("PowerOn",false);
    if (handler>=0) {push_body(handlers[handler].body);drive();}
    if (payout.active) fail("PowerOn must finish initialization without a timed payout");
    return error.empty();
}
bool GameProgram::active() const
{
    return value("GameActive")!=0;
}
int64_t GameProgram::value(const std::string &name) const
{
    const int index=object_index(name);
    return index<0 ? 0 : objects[index].value;
}
int64_t GameProgram::display_value(const char *element, const char *fallback) const
{
    for (const auto &display:displays) if (display.element==element) return objects[display.object].value;
    return value(fallback);
}
void GameProgram::start()
{
    if (!error.empty() || active()) return;
    for (bool &seen:arrival_seen) seen=false;
    budget=10000;finish_bonus();
    const int handler=handler_index(start_behavior,false);
    if (handler>=0) {push_body(handlers[handler].body);drive();}
}
void GameProgram::done()
{
    if (!error.empty() || !active()) return;
    budget=10000;
    const bool draining=payout.active;
    finish_bonus();
    if (!active() || !error.empty()) return;

    // A drain already paying out must not run a second time.
    const int drain=handler_index("BallDrain",true);
    if (!draining && drain>=0) {
        const int again=object_index("ShootAgain");
        if (again>=0 && !objects[again].counter) {
            objects[again].mode="Off";
            objects[again].value=0;
            objects[again].flashing=false;
        }
        push_body(handlers[drain].body);
        drive();
        finish_bonus();
    }
    const int over=handler_index("GameOver",false);
    if (active() && error.empty() && over>=0) {
        push_body(handlers[over].body);
        drive();
        finish_bonus();
    }
    if (active() && error.empty()) {
        Object &state=objects[object_index("GameActive")];
        state.mode="Off";
        state.value=0;
        for (auto &item:objects) item.flashing=false;
    }
}
void GameProgram::arrival(unsigned port)
{
    arrival(port,now);
}
void GameProgram::arrival(unsigned port, uint32_t timestamp)
{
    if (!error.empty()) return;
    if (port>=24 || (arrival_seen[port] && timestamp-last_arrival[port]<100U)) return;
    now=timestamp;
    budget=10000;finish_bonus();
    if (!active()) return;
    for (const auto &binding:hardware) if (binding.port==port && binding.sensor) {
        arrival_seen[port]=true;last_arrival[port]=timestamp;
        const int handler=handler_index(objects[binding.object].name,true);
        if (handler>=0) {push_body(handlers[handler].body);drive();}
        break;
    }
}
void GameProgram::tick(uint32_t timestamp)
{
    now=timestamp;budget=10000;
    for (auto &object:objects) {
        if (object.flashing && static_cast<int32_t>(now-object.flash_due)>=0) object.flashing=false;
    }
    while (payout.active && static_cast<int32_t>(now-payout.due)>=0 && error.empty() && step()) {
        pay(false);
        if (objects[payout.source].value>0) payout.due+=payout.interval;
        else {payout.active=false;drive();}
    }
}
uint32_t GameProgram::color(const Binding &binding) const
{
    const Object &object=objects[binding.object];
    const bool detected=binding.sensor && binding.led && object.flashing;
    const std::string mode=detected ? "detected" : lower(object.mode);
    for (const auto &appearance:binding.appearances) if (lower(appearance.name)==mode) return appearance.rgb;
    if (detected) return 0x008000U; // CSS Green
    if (mode=="off") return 0;
    for (const auto &appearance:binding.appearances) if (lower(appearance.name)=="on") return appearance.rgb;
    return 0xFFFFFF;
}
