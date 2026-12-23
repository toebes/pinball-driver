#ifndef PINBALL_GAME_PROGRAM_H
#define PINBALL_GAME_PROGRAM_H
#include <stdint.h>
#include <string>
#include <vector>

/* Platform-independent interpreter for the same language as PinballEditor. */
class GameProgram {
public:
    static constexpr int64_t max_integer = 9007199254740991LL;
    struct Match {
        std::string callback;
        int64_t minimum = 0;
        unsigned first = 0, last = 0;
        std::vector<int64_t> values;
    };
    struct Object {
        std::string name, mode = "Off";
        bool counter = false;
        bool flashing = false;
        uint32_t flash_due = 0;
        int64_t value = 0, limit = max_integer;
        Match match;
    };
    struct Appearance { std::string name; uint32_t rgb; };
    struct Binding {
        unsigned port;
        int object;
        bool sensor, led;
        std::vector<Appearance> appearances;
    };
    struct Display { std::string element; int object; };
    std::string name, error, start_behavior = "GameStart";
    std::vector<Object> objects;
    std::vector<Binding> hardware;
    std::vector<Display> displays;

    bool load(const char *json);
    bool initialize();
    void start();
    void done();
    void arrival(unsigned port);
    void arrival(unsigned port, uint32_t timestamp);
    void tick(uint32_t now);
    bool active() const;
    int object_index(const std::string &name) const;
    int64_t value(const std::string &name) const;
    int64_t display_value(const char *element, const char *fallback) const;
    uint32_t color(const Binding &binding) const;
    uint64_t (*random_bits)() = nullptr;

private:
    friend class GameParser;
    enum Kind { Number, Boolean, Text, Reference, Call, Group, Conditional, Action };
    struct Node {
        Kind kind;
        int64_t number = 0;
        std::string text, object;
        std::vector<int> children;
    };
    struct Handler { std::string name; int body; bool rollover; };
    struct Value {
        Kind kind = Number;
        int64_t number = 0;
        std::string text;
    };
    struct Payout {
        bool active = false;
        int source = -1, destination = -1;
        int64_t step = 1000, multiplier = 1;
        uint32_t interval = 250, due = 0;
    } payout;
    std::vector<Node> nodes;
    std::vector<Handler> handlers;
    std::vector<int> todo;
    uint32_t now = 0;
    uint32_t last_arrival[24] = {};
    bool arrival_seen[24] = {};
    int budget = 0;
    int immediate_depth = 0;
    bool fail(const std::string &message);
    bool step();
    int handler_index(const std::string &name, bool rollover) const;
    bool validate_node(int index, unsigned depth = 0);
    Value evaluate(int index, unsigned depth = 0);
    void execute(int index);
    void drive();
    void push_body(int index);
    void run_immediate(const std::string &behavior);
    void add(int object, int64_t amount);
    void finish_bonus();
    void pay(bool finish);
};

bool game_parse_color(const std::string &text, uint32_t &rgb);
#endif
