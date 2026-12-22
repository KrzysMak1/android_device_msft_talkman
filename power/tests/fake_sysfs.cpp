#include "fake_sysfs.h"

#include <Sysfs.h>
#include <android-base/properties.h>
#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>

namespace {

std::recursive_mutex gLock;
std::string gDir;
std::set<std::string> gFail;
std::map<std::string, int> gWrites;
std::map<std::string, std::string> gProps;
std::string gHookNode, gHookValue;
std::function<void()> gHook;

std::string file(const std::string &node) {
    std::string name = node;
    for (char &c : name)
        if (c == '/')
            c = '_';
    return gDir + "/" + name;
}

bool exists(const std::string &node) {
    return access(file(node).c_str(), F_OK) == 0;
}

std::string load(const std::string &node) {
    std::ifstream in(file(node));
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

void store(const std::string &node, const std::string &value) {
    std::ofstream(file(node), std::ios::trunc) << value;
}

bool endsWith(const std::string &s, const std::string &tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

std::string sibling(const std::string &node, const std::string &name) {
    return node.substr(0, node.rfind('/') + 1) + name;
}

/* kgsl and cpufreq clamp one limit to the other one. */
std::string clamped(const std::string &node, const std::string &value) {
    const struct {
        const char *node, *other;
        bool atMost;
    } rules[] = {
            {"max_pwrlevel", "min_pwrlevel", true},
            {"min_pwrlevel", "max_pwrlevel", false},
            {"scaling_min_freq", "scaling_max_freq", true},
    };
    for (const auto &r : rules) {
        if (!endsWith(node, std::string("/") + r.node) || !exists(sibling(node, r.other)))
            continue;
        long v = atol(value.c_str());
        long o = atol(load(sibling(node, r.other)).c_str());
        if (r.atMost ? v > o : v < o)
            return std::to_string(o);
    }
    return value;
}

}  // namespace

namespace fake {

void init(const std::string &dir) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    gDir = dir;
    mkdir(dir.c_str(), 0700);
    gFail.clear();
    gWrites.clear();
    gProps.clear();
    gHook = nullptr;
}

void set(const std::string &node, const std::string &value) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    store(node, value);
}

std::string get(const std::string &node) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    return load(node);
}

void remove(const std::string &node) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    unlink(file(node).c_str());
}

void failWrites(const std::string &node, bool fail) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    if (fail)
        gFail.insert(node);
    else
        gFail.erase(node);
}

int writes() {
    std::lock_guard<std::recursive_mutex> l(gLock);
    int n = 0;
    for (const auto &kv : gWrites)
        n += kv.second;
    return n;
}

int writesTo(const std::string &node) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    return gWrites[node];
}

void afterWrite(const std::string &node, const std::string &value, std::function<void()> fn) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    gHookNode = node;
    gHookValue = value;
    gHook = fn;
}

void setProp(const std::string &key, const std::string &value) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    gProps[key] = value;
}

}  // namespace fake

namespace android {
namespace base {
std::string GetProperty(const std::string &key, const std::string &default_value) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    auto it = gProps.find(key);
    return it == gProps.end() ? default_value : it->second;
}
}  // namespace base
}  // namespace android

namespace talkman {
namespace power {

int writeNode(const char *path, const char *value) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    gWrites[path]++;
    if (!exists(path))
        return -ENOENT;
    if (gFail.count(path))
        return -EACCES;
    store(path, clamped(path, value));
    if (gHook && gHookNode == path && gHookValue == value) {
        auto fn = gHook;
        gHook = nullptr;
        fn();
    }
    return 0;
}

int writeIntNode(const char *path, int value) {
    return writeNode(path, std::to_string(value).c_str());
}

int readNode(const char *path, std::string *out) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    if (!exists(path))
        return -ENOENT;
    *out = load(path);
    return 0;
}

int readFile(const char *path, std::string *out) {
    return readNode(path, out);
}

int readIntNode(const char *path, int *out) {
    std::string s;
    int rc = readNode(path, &s);
    if (rc < 0)
        return rc;
    char *end = nullptr;
    long v = strtol(s.c_str(), &end, 10);
    if (end == s.c_str())
        return -EINVAL;
    *out = static_cast<int>(v);
    return 0;
}

bool nodeExists(const char *path) {
    std::lock_guard<std::recursive_mutex> l(gLock);
    return exists(path);
}

}  // namespace power
}  // namespace talkman
