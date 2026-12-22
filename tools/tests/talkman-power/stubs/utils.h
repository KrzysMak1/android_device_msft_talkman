#pragma once
#define CHECK_HANDLE(x) ((x) > 0)
int interaction_with_handle(int handle, int duration, int num, int opt_list[]);
void release_request(int handle);
