#ifndef CHAROS_STRING_H
#define CHAROS_STRING_H

#include <stddef.h>
#include <stdint.h>

size_t strlen(const char* s);
int strcmp(const char* a, const char* b);
int strncmp(const char* a, const char* b, size_t n);
char* strcpy(char* dst, const char* src);
char* strncpy(char* dst, const char* src, size_t n);
char* strcat(char* dst, const char* src);
size_t strlcpy(char* dst, const char* src, size_t size);
size_t strlcat(char* dst, const char* src, size_t size);
int memcmp(const void* a, const void* b, size_t n);
void* memcpy(void* dst, const void* src, size_t n);
void* memset(void* s, int c, size_t n);
char* strtok(char* str, const char* delim);
void* memmove(void* dst, const void* src, size_t n);
int atoi(const char* s);

#endif