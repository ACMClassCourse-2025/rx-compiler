#pragma once

#include "rx/ir/ir.hpp"

namespace rx::ir {

    // 只提升访问局限在同一个基本块内的标量 Alloca。
    void promoteSafeAllocas(IRModule& module);

}
