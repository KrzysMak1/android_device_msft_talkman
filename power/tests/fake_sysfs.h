/*
 * Replacement for Sysfs.cpp: each node is a file in a temporary directory.
 * Writes behave like the msm-3.10 nodes where the HAL depends on it.
 */
#pragma once
#include <functional>
#include <string>

namespace fake {

void init(const std::string &dir);
void set(const std::string &node, const std::string &value); /* somebody else writes */
std::string get(const std::string &node);                    /* "" if missing */
void remove(const std::string &node);
void failWrites(const std::string &node, bool fail);
int writes();                                /* HAL writes so far */
int writesTo(const std::string &node);
/* Runs once, right after the HAL wrote value to node. */
void afterWrite(const std::string &node, const std::string &value, std::function<void()> fn);
void setProp(const std::string &key, const std::string &value);

}  // namespace fake
