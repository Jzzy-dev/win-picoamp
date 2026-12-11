// proc.h - other programs (ffmpeg, ffprobe, yt-dlp, python) run by PicoAmp,
// without a window, their output read through a pipe. UTF-8 everywhere.
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct proc proc;

// argv[0]: the program (a full path, or found on the PATH); NULL-terminated.
// merge: its error output comes with the output (else it is dropped).
proc  *proc_start(const char *const *argv, bool merge);
long   proc_read(proc *p, void *buf, size_t n);         // the output; 0: its end, -1: an error
// a line of the output ('\n' or '\r' ends one, so progress lines come too);
// false at its end
bool   proc_line(proc *p, char *line, size_t n);
// with a pipe to its input as well (proc_write), its output and error output merged;
// show: its own window may show (openMSX), else none
proc  *proc_start_in(const char *const *argv, bool show);
bool   proc_write(proc *p, const void *buf, size_t n);
bool   proc_running(proc *p);
unsigned long proc_id(proc *p);      // (its process id, 0 for none)
int    proc_wait(proc *p);                              // its exit code (-1: none); frees p
void   proc_kill(proc *p);                              // (then proc_wait)
// run it to the end: its first line of output (version, ...) and exit code
int    proc_run(const char *const *argv, char *first, size_t n);

// where a program is: next to PicoAmp (or in its tools\ folder), then the
// PATH (and on Windows WinGet's links). name without ".exe". false: nowhere.
bool   proc_which(const char *name, char *out, size_t n);
bool   proc_rename(const char *from, const char *to);   // (replaces to)
