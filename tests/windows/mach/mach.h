// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#pragma once
// What a benchmark reads of the process's memory.
#include "../unistd.h"
struct task_vm_info_data_t {
    double phys_footprint, resident_size;
};
using task_info_t = int*;
using mach_msg_type_number_t = unsigned;
#define TASK_VM_INFO_COUNT 0
#define TASK_VM_INFO 0
#define KERN_SUCCESS 0
inline int mach_task_self() { return 0; }
inline int task_info(int, int, task_info_t out, mach_msg_type_number_t*)
{
    auto* i = reinterpret_cast<task_vm_info_data_t*>(out);
    i->phys_footprint = dn::winposix::privateBytes();
    i->resident_size = dn::winposix::residentBytes();
    return 0;
}
