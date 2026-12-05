/* string.h - String and memory utility functions */
#ifndef STRING_H
#define STRING_H

#include "types.h"

size_t strlen(const char* str);
int strcmp(const char* str1, const char* str2);
int strncmp(const char* str1, const char* str2, size_t n);
char* strcpy(char* dest, const char* src);
char* strncpy(char* dest, const char* src, size_t n);

void* memset(void* dest, int val, size_t len);
void* memcpy(void* dest, const void* src, size_t len);

void itoa(int32_t value, char* buf, int base);
void utoa(uint32_t value, char* buf, int base);
int32_t atoi(const char* str);

#endif
