/*
 * Copyright (C) 2025 Roy Roy123ty@hotmail.com
 * 
 * This file is part of Solum OS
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

#ifndef LOGK_H
#define LOGK_H

#include "libc/string.h"

#define KERN_EMERG  "<0>"
#define KERN_ALERT  "<1>"
#define KERN_CRIT   "<2>"
#define KERN_ERR    "<3>"
#define KERN_WARN   "<4>"
#define KERN_NOTICE "<5>"
#define KERN_INFO   "<6>"
#define KERN_DEBUG  "<7>"

/* Open /System/Log/kernel.log and begin recording all log messages to
 * it. Called from init/main.c right after the "Welcome to Solum OS"
 * banner. Before this call, logk() output goes only to the TTY
 * (filtered by level). After this call, ALL levels are written to the
 * log file; the TTY still only shows level <= KERN_ERR. */
void logk_init(void);

void logk(const char *format, ...);

#endif