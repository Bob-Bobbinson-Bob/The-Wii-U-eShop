#pragma once
#include <cstdint>

struct hostent {
    char *h_name;
    char **h_aliases;
    int h_addrtype;
    int h_length;
    char **h_addr_list;
};

struct hostent *gethostbyname(const char *name);
int inet_pton(int af, const char *src, void *dst);
