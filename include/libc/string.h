/*
 * Copyright (C) 2025 Roy Roy123ty@hotmail.com
 *
 * This file is part of Solum OS
 *
 * It is free software licensed under the
 * GNU General Public License version 3 (GPLv3).
 *
 * This file is based on the ViudiraTech Uinxed-Kernel project
 * (https://github.com/ViudiraTech/Uinxed-Kernel), which was licensed under the
 * Apache License, Version 2.0, Neo Aether OS project
 * (https://github.com/aether-os-studio/naos), which was licensed under the
 * GNU General Public License version 3 (GPLv3), CoolPot OS project
 * (https://github.com/plos-clan/CoolPotOS), which was licensed under the
 * MIT License.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef STRING_H
#define STRING_H

#include <stddef.h>
#include <stdint.h>

/* -------- memory primitives -------- */

void *memcpy(void *dest, const void *src, size_t n);
void *memset(void *s, int c, size_t n);
void *memmove(void *dest, const void *src, size_t n);
int   memcmp(const void *s1, const void *s2, size_t n);
void *memchr(const void *s, int c, size_t n);

/* Reverse-memchr: scan the last `n` bytes of `s` for `c`. */
const void *memrchr(const void *s, int c, size_t n);

/* Two-way memchr: returns the offset of the first byte that equals
 * either c1 or c2, or n if neither is found. */
size_t memchr2(const void *s, int c1, int c2, size_t n);

/* Substring search. */
const void *memmem(const void *haystack, size_t hlen,
                   const void *needle,   size_t nlen);

/* -------- string length & comparison -------- */

size_t strlen(const char *s);
size_t strnlen(const char *s, size_t max);

int strcmp (const char *s1, const char *s2);
int strncmp(const char *s1, const char *s2, size_t n);

/* Case-insensitive variants. */
int strcasecmp (const char *s1, const char *s2);
int strncasecmp(const char *s1, const char *s2, size_t n);

/* -------- string copy & concat -------- */

char *strcpy (char *dest, const char *src);
char *strncpy(char *dest, const char *src, size_t n);

/* Safer BSD variants. Returns dest. Always NUL-terminates when dlen>0. */
size_t strlcpy(char *dest, const char *src, size_t dlen);
size_t strlcat(char *dest, const char *src, size_t dlen);

char *strcat(char *dest, const char *src);
char *strncat(char *dest, const char *src, size_t n);

/* -------- character / substring search -------- */

char  *strchr (const char *s, int c);
char  *strrchr(const char *s, int c);
char  *strchrnul(const char *s, int c);
char  *strstr(const char *haystack, const char *needle);
char  *strcasestr(const char *haystack, const char *needle);

/* Span helpers. */
size_t strspn (const char *s, const char *accept);
size_t strcspn(const char *s, const char *reject);
char  *strpbrk(const char *s, const char *accept);

/* -------- tokenisation -------- */

char *strtok(char *str, const char *delim, char **saveptr);
char *strsep(char **strp, const char *delim);

/* -------- numeric -------- */

long strtol(const char *str, char **endptr, int base);
unsigned long strtoul(const char *str, char **endptr, int base);

/* -------- duplicate (kernel-safe; backed by kmalloc) --------
 * strdup/strndup are declared here but implemented in libc/string.c
 * using the kernel heap. Callers must kfree() the result. */

char *strdup(const char *s);
char *strndup(const char *s, size_t n);

#endif
