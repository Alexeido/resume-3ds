// The little that luma-pm/resume.c uses of Luma's pm.
#pragma once
#include <3ds.h>
typedef struct { Handle handle; u32 pid; } ProcessData;
typedef struct { int unused; } ProcessList;
typedef struct { ProcessList processList; } Manager;
extern Manager g_manager;
ProcessData *ProcessList_FindProcessById(const ProcessList *list, u32 pid);
Result ProcessData_Notify(const ProcessData *process, u32 id);
