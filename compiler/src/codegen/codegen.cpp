#include "rx/codegen/codegen.hpp"

#include <algorithm>
#include <stdexcept>

namespace rx::codegen {

    // 类型字节对齐
    std::size_t alignTo(std::size_t offset, std::size_t alignment) {
        return (offset + alignment - 1) / alignment * alignment;
    }

    // 安排一段空间，返回栈帧中的位置
    std::size_t reserve(std::size_t& cursor, std::size_t size, std::size_t alignment) {
        cursor = alignTo(cursor, alignment);
        std::size_t offset = cursor;
        cursor += size;
        return offset;
    }


    // 计算结构体里某个字段的偏移
    const std::vector<ir::IRType>& fieldsOf(const ir::IRModule& module, const ir::IRType& type) {
        if (type.kind == ir::IRTypeKind::LiteralStruct) {
            return type.fields;
        }
        for (const ir::IRTypeDef& definition : module.type_defs) {
            if (definition.name == type.name) {
                return definition.fields;
            }
        }
        throw std::runtime_error("Unknown IR struct: " + type.name);
    }

    // 整数与指针类似
    bool isScalar(const ir::IRType& type) {
        return type.kind == ir::IRTypeKind::Integer || type.kind == ir::IRTypeKind::Pointer;
    }

    // s寄存器保存的SSA值，在函数调用后这些值保持不变
    const PhysReg valueRegisters[] = {
        PhysReg::S1, PhysReg::S2, PhysReg::S3, PhysReg::S4,
        PhysReg::S5, PhysReg::S6, PhysReg::S7, PhysReg::S8,
        PhysReg::S9, PhysReg::S10, PhysReg::S11
    };

    // 给参数和SSA安排位置先放s寄存器后栈，Call结果统一放栈，内部调用可以跳过寄存器写入栈
    void allocateValue(FrameLayout& frame, const ir::IRValue& value, std::size_t& cursor, 
         std::size_t& next_register, std::size_t size, std::size_t alignment, bool call_result) {

        ValueLocation location;
        const std::size_t register_count = sizeof(valueRegisters) / sizeof(valueRegisters[0]);

        if (isScalar(value.type) && !call_result && next_register < register_count) {
            location.kind = LocationKind::Register;
            location.reg = valueRegisters[next_register++];
            location.size = size;
            frame.used_registers.push_back(location.reg);
        } else {
            location.kind = LocationKind::Stack;
            
            const std::size_t slot_size = isScalar(value.type) ? 4 : std::max(std::size_t(1), size);
            const std::size_t slot_align = isScalar(value.type) ? 4 : alignment;

            location.offset = static_cast<int>(reserve(cursor, slot_size, slot_align));
            location.size = slot_size;
        }
        frame.values[value.id] = location;
    }

    namespace {

        // 将物理寄存器转换为输出名称
        const char* registerName(PhysReg reg) {
            switch (reg) {
                case PhysReg::Zero: return "zero";
                case PhysReg::RA: return "ra";// 返回值
                case PhysReg::SP: return "sp";// 栈指针

                case PhysReg::T0: return "t0";
                case PhysReg::T1: return "t1";
                case PhysReg::T2: return "t2";
                case PhysReg::T3: return "t3";

                case PhysReg::A0: return "a0";
                case PhysReg::A1: return "a1";
                case PhysReg::A2: return "a2";
                case PhysReg::A3: return "a3";
                case PhysReg::A4: return "a4";
                case PhysReg::A5: return "a5";
                case PhysReg::A6: return "a6";
                case PhysReg::A7: return "a7";

                case PhysReg::S1: return "s1";
                case PhysReg::S2: return "s2";
                case PhysReg::S3: return "s3";
                case PhysReg::S4: return "s4";
                case PhysReg::S5: return "s5";
                case PhysReg::S6: return "s6";
                case PhysReg::S7: return "s7";
                case PhysReg::S8: return "s8";
                case PhysReg::S9: return "s9";
                case PhysReg::S10: return "s10";
                case PhysReg::S11: return "s11";
            }
            throw std::runtime_error("Unknown physical register");
        }

        // 数组和结构体不能直接放进一个物理寄存器
        bool isAggregateType(const ir::IRType& type) {
            return type.kind == ir::IRTypeKind::Array ||
                type.kind == ir::IRTypeKind::NamedStruct ||
                type.kind == ir::IRTypeKind::LiteralStruct;
        }

        // 记录ssa生命周期
        struct LiveInterval {
            ir::IRValue value;
            ir::BlockId block = 0;
            std::size_t begin = 0;
            std::size_t end = 0;
            bool has_definition = false;
            bool same_block_uses = true;
            bool can_use_register = false;
        };

        std::unordered_map<ir::ValueId, LiveInterval> recordSSALifetimes(
            const ir::IRFunction& function
        ) {
            std::unordered_map<ir::ValueId, LiveInterval> intervals;
            std::unordered_map<ir::BlockId, std::size_t> block_end_positions;

            // 参数也记录生命周期，但暂时沿用原来的分配方式
            for (const ir::IRValue& parameter : function.parameters) {
                LiveInterval interval;
                interval.value = parameter;
                interval.same_block_uses = false;
                intervals[parameter.id] = interval;
            }

            std::size_t position = 0;

            // 先记录每个SSA值的定义位置
            for (const ir::IRBasicBlock& block : function.blocks) {
                for (const ir::IRInstruction& inst : block.instructions) {
                    if (inst.has_result) {
                        LiveInterval interval;
                        interval.value = inst.result;
                        interval.block = block.id;
                        interval.begin = position;
                        interval.end = position;
                        interval.has_definition = true;
                        interval.same_block_uses = true;
                        interval.can_use_register =
                            inst.opcode != ir::IROpcode::Alloca &&
                            inst.opcode != ir::IROpcode::Call &&
                            isScalar(inst.result.type);

                        intervals[inst.result.id] = interval;
                    }

                    block_end_positions[block.id] = position;
                    ++position;
                }

                if (block.instructions.empty()) {
                    block_end_positions[block.id] = position;
                }
            }

            // 再记录每个SSA值的使用位置
            position = 0;

            for (const ir::IRBasicBlock& block : function.blocks) {
                for (const ir::IRInstruction& inst : block.instructions) {
                    auto recordUse = [&](const ir::IRValue& value) {
                        if (value.kind != ir::IRValueKind::Temporary &&
                            value.kind != ir::IRValueKind::Parameter) {
                            return;
                        }

                        auto it = intervals.find(value.id);
                        if (it == intervals.end()) return;

                        LiveInterval& interval = it->second;
                        interval.end = std::max(interval.end, position);

                        if (!interval.has_definition || interval.block != block.id) {
                            interval.same_block_uses = false;
                        }
                    };

                    for (const ir::IRValue& operand : inst.operands) {
                        recordUse(operand);
                    }

                    recordUse(inst.callee);

                    // Phi 的 incoming 在前驱边上使用，保守地不参与块内寄存器复用
                    for (const ir::IRPhiIncoming& incoming : inst.incoming) {
                        if (incoming.value.kind != ir::IRValueKind::Temporary &&
                            incoming.value.kind != ir::IRValueKind::Parameter) {
                            continue;
                        }

                        auto it = intervals.find(incoming.value.id);
                        if (it == intervals.end()) continue;

                        auto end_it = block_end_positions.find(incoming.block);
                        if (end_it != block_end_positions.end()) {
                            it->second.end = std::max(it->second.end, end_it->second);
                        }

                        it->second.same_block_uses = false;
                    }

                    ++position;
                }
            }

            for (auto& entry : intervals) {
                LiveInterval& interval = entry.second;
                interval.can_use_register =
                    interval.has_definition &&
                    interval.same_block_uses &&
                    interval.can_use_register;
            }

            return intervals;
        }

    }

    CodeGenerator::CodeGenerator(const ir::IRModule& module) : module_(module) {}

    // 计算类型占用的空间，结构体还要算对齐
    std::size_t CodeGenerator::sizeOf(const ir::IRType& type) const {
        switch (type.kind) {
            case ir::IRTypeKind::Void:
                return 0;

            case ir::IRTypeKind::Integer:
                return (type.bits + 7) / 8;

            case ir::IRTypeKind::Pointer:
                return 4; // RV32的指针占4字节

            case ir::IRTypeKind::Array:
                return sizeOf(*type.element) * type.length;

            case ir::IRTypeKind::NamedStruct:
            case ir::IRTypeKind::LiteralStruct: {
                const std::vector<ir::IRType>& fields = fieldsOf(module_, type);
                std::size_t offset = 0;
                for (const ir::IRType& field : fields) {
                    offset = alignTo(offset, alignOf(field));
                    offset += sizeOf(field);
                }
                return alignTo(offset, alignOf(type));
            }
        }
        return 0;
    }

    // 计算对齐要求，结构体以对齐要求最大的字段为准
    std::size_t CodeGenerator::alignOf(const ir::IRType& type) const {
        switch (type.kind) {
            case ir::IRTypeKind::Void:
                return 1;

            case ir::IRTypeKind::Integer: {
                std::size_t bytes = (type.bits + 7) / 8;
                if (bytes <= 1) return 1;
                if (bytes <= 2) return 2;
                if (bytes <= 4) return 4;
                return 8;
            }

            case ir::IRTypeKind::Pointer:
                return 4;

            case ir::IRTypeKind::Array:
                return alignOf(*type.element);

            case ir::IRTypeKind::NamedStruct:
            case ir::IRTypeKind::LiteralStruct: {
                const std::vector<ir::IRType>& fields = fieldsOf(module_, type);
                std::size_t result = 1;
                for (const ir::IRType& field : fields) {
                    result = std::max(result, alignOf(field));
                }
                return result;
            }
        }
        return 1;
    }

    // 复制一段内存，在dst和src中保存目标地址和源地址，复制过程中会移动这两个地址，不能再调用原先的地址
    void CodeGenerator::copyBytes(
        PhysReg dst,
        PhysReg src,
        std::size_t size
    ) {
        if (size == 0 || dst == src) return;

        const char* d = registerName(dst);
        const char* s = registerName(src);

        const std::string prefix = ".Lrx_copy_" + std::to_string(copy_label_++);

        const std::string forward = prefix + "_forward";
        const std::string backward = prefix + "_backward";
        const std::string done = prefix + "_done";

        // 目标地址在源地址之前，或者两段内存不重叠
        *out_ << "\tbeq " << d << ", " << s << ", " << done << "\n";
        *out_ << "\tbltu " << d << ", " << s << ", " << forward << "\n";

        *out_ << "\tli t2, " << size << "\n";
        *out_ << "\tadd t2, " << s << ", t2\n";
        *out_ << "\tbgeu " << d << ", t2, " << forward << "\n";

        // 目标区域覆盖源区域时，从末尾开始复制
        *out_ << "\tli t2, " << size << "\n";
        *out_ << "\tadd " << d << ", " << d << ", t2\n";
        *out_ << "\tadd " << s << ", " << s << ", t2\n";

        *out_ << backward << ":\n";
        *out_ << "\taddi " << d << ", " << d << ", -1\n";
        *out_ << "\taddi " << s << ", " << s << ", -1\n";
        *out_ << "\tlbu t3, 0(" << s << ")\n";
        *out_ << "\tsb t3, 0(" << d << ")\n";
        *out_ << "\taddi t2, t2, -1\n";
        *out_ << "\tbnez t2, " << backward << "\n";
        *out_ << "\tj " << done << "\n";

        // 其他情况从头开始复制
        *out_ << forward << ":\n";
        *out_ << "\tli t2, " << size << "\n";

        *out_ << prefix << "_loop:\n";
        *out_ << "\tlbu t3, 0(" << s << ")\n";
        *out_ << "\tsb t3, 0(" << d << ")\n";
        *out_ << "\taddi " << s << ", " << s << ", 1\n";
        *out_ << "\taddi " << d << ", " << d << ", 1\n";
        *out_ << "\taddi t2, t2, -1\n";
        *out_ << "\tbnez t2, " << prefix << "_loop\n";

        *out_ << done << ":\n";
    }

    // 从第一个字段开始排布，找到目标字段在结构体中的位置
    std::size_t CodeGenerator::fieldOffset(const ir::IRType& type, std::size_t index) const {
        const std::vector<ir::IRType>& fields = fieldsOf(module_, type);
        std::size_t offset = 0;
        for (std::size_t i = 0; i <= index; ++i) {
            offset = alignTo(offset, alignOf(fields[i]));
            if (i == index) return offset;
            offset += sizeOf(fields[i]);
        }
        return offset;
    }

    // 只有声明、没有函数体的是外部函数，调用时要使用标准ABI
    bool CodeGenerator::isExternalFunction(const std::string& name) const {
        for (const ir::IRFunction& function : module_.functions) {
            if (function.name == name) return function.is_declaration;
        }
        return true;
    }

    // 先扫描整个函数，分配所需寄存器和栈空间
    void CodeGenerator::buildFrame(const ir::IRFunction& function) {
        frame_ = FrameLayout{};

        // 记录ssa生命周期
        const auto live_intervals = recordSSALifetimes(function);

        std::size_t cursor = 0;
        std::size_t next_register = 0;

        // 参数也需要分配存储位置
        for (const ir::IRValue& parameter : function.parameters) {
            allocateValue(
                frame_, parameter, cursor, next_register,
                sizeOf(parameter.type), alignOf(parameter.type), false
            );
        }

        // 所有基本块共用一个栈帧
        std::size_t max_outgoing_size = 0;
        std::size_t max_outgoing_align = 4;

        for (const ir::IRBasicBlock& block : function.blocks) {
            for (const ir::IRInstruction& inst : block.instructions) {

                // 为Alloca对象分配地址
                if (inst.opcode == ir::IROpcode::Alloca) {
                    const std::size_t size = sizeOf(inst.source_type);
                    const std::size_t alignment = (inst.alignment != 0) ? inst.alignment : alignOf(inst.source_type);

                    ValueLocation location;
                    location.kind = LocationKind::Alloca;

                    location.offset = static_cast<int>(reserve(cursor, std::max(std::size_t(1), size), alignment));
                    location.size = size;

                    frame_.values[inst.result.id] = location;
                }
                else if (inst.has_result) {
                    auto interval = live_intervals.find(inst.result.id);

                    if (interval == live_intervals.end() || !interval->second.can_use_register) {
                        allocateValue(
                            frame_, inst.result, cursor, next_register,
                            sizeOf(inst.result.type), alignOf(inst.result.type),
                            inst.opcode == ir::IROpcode::Call
                        );
                    }
                }

                // 计算函数调用需要的参数空间
                if (inst.opcode == ir::IROpcode::Call) {
                    std::size_t args_size = 0;

                    if (isExternalFunction(inst.callee.name)) {
                        // 外部调用前8个参数使用寄存器，剩余参数暂存在栈帧中
                        if (inst.operands.size() > 8) {
                            args_size = (inst.operands.size() - 8) * 4;
                        }
                    }
                    else {
                        // 内部调用的所有参数都放入缓冲区
                        for (const ir::IRValue& argument : inst.operands) {
                            const std::size_t alignment = alignOf(argument.type);

                            max_outgoing_align = std::max(max_outgoing_align, alignment);

                            args_size = alignTo(args_size, alignment);
                            args_size += sizeOf(argument.type);
                        }
                    }

                    max_outgoing_size = std::max(max_outgoing_size, args_size);
                }
            }
        }

        // 按生命周期区间扫描，复用已经结束生命周期的寄存器
        const std::size_t register_count = sizeof(valueRegisters) / sizeof(valueRegisters[0]);
        std::vector<PhysReg> available_registers;

        for (std::size_t i = next_register; i < register_count; ++i) {
            available_registers.push_back(valueRegisters[i]);
        }

        struct ActiveInterval {
            std::size_t end;
            PhysReg reg;
        };

        for (const ir::IRBasicBlock& block : function.blocks) {
            std::vector<const LiveInterval*> block_intervals;

            for (const auto& entry : live_intervals) {
                const LiveInterval& interval = entry.second;

                if (interval.can_use_register && interval.block == block.id) {
                    block_intervals.push_back(&interval);
                }
            }

            std::sort(
                block_intervals.begin(),
                block_intervals.end(),
                [](const LiveInterval* left, const LiveInterval* right) {
                    if (left->begin != right->begin) {
                        return left->begin < right->begin;
                    }
                    return left->value.id < right->value.id;
                }
            );

            std::vector<ActiveInterval> active;
            std::vector<PhysReg> free_registers = available_registers;

            for (const LiveInterval* interval : block_intervals) {
                // 右端点严格小于当前时间戳时，寄存器才可以复用
                for (auto it = active.begin(); it != active.end();) {
                    if (it->end < interval->begin) {
                        free_registers.push_back(it->reg);
                        it = active.erase(it);
                    } else {
                        ++it;
                    }
                }

                ValueLocation location;
                location.size = sizeOf(interval->value.type);

                if (!free_registers.empty()) {
                    location.kind = LocationKind::Register;
                    location.reg = free_registers.back();
                    free_registers.pop_back();

                    if (std::find(
                        frame_.used_registers.begin(),
                        frame_.used_registers.end(),
                        location.reg
                    ) == frame_.used_registers.end()) {
                        frame_.used_registers.push_back(location.reg);
                    }

                    active.push_back({interval->end, location.reg});
                } else {
                    location.kind = LocationKind::Stack;
                    location.offset = static_cast<int>(reserve(cursor, 4, 4));
                    location.size = 4;
                }

                frame_.values[interval->value.id] = location;
            }
        }

        // 不同调用不会同时使用这块区域，按最大的一次调用预留空间
        frame_.outgoing_args_size = max_outgoing_size;

        if (max_outgoing_size != 0) {
            frame_.outgoing_args_offset = static_cast<int>(reserve(cursor, max_outgoing_size, max_outgoing_align));
        }

        frame_.incoming_args_offset = static_cast<int>(reserve(cursor, 4, 4));
        frame_.incoming_ret_offset = static_cast<int>(reserve(cursor, 4, 4));
        frame_.ra_offset = static_cast<int>(reserve(cursor, 4, 4));

        for (PhysReg reg : frame_.used_registers) {
            frame_.saved_register_offsets[reg] = static_cast<int>(reserve(cursor, 4, 4));
        }

        frame_.frame_size = static_cast<int>(alignTo(cursor, 16));
    }



    // 计算栈上地址
    void CodeGenerator::stackAddress(PhysReg dst, int offset) {
        const char* reg = registerName(dst);

        if (offset >= -2048 && offset <= 2047) {
            *out_ << "\taddi " << reg << ", sp, " << offset << "\n";
        } else { //超过立即数范围，拆分为两条指令
            *out_ << "\tli " << reg << ", " << offset << "\n";
            *out_ << "\tadd " << reg << ", sp, " << reg << "\n";
        }
    }

    // 从栈帧读取一个字或一个字节
    void CodeGenerator::stackLoad(PhysReg dst, int offset, bool byte) {
        const char* reg = registerName(dst);
        const char* op = byte ? "lbu" : "lw";//位数不同会使用lbu和lw两种不同指令

        if (offset >= -2048 && offset <= 2047) {
            *out_ << "\t" << op << " " << reg << ", " << offset << "(sp)\n";
        } else {
            PhysReg temp = dst == PhysReg::T3 ? PhysReg::T2 : PhysReg::T3;
            const char* temp_name = registerName(temp);

            *out_ << "\tli " << temp_name << ", " << offset << "\n";
            *out_ << "\tadd " << temp_name << ", sp, " << temp_name << "\n";
            *out_ << "\t" << op << " " << reg << ", 0(" << temp_name << ")\n";
        }
    }

    // 向栈帧写入一个字或一个字节，保存栈帧
    void CodeGenerator::stackStore(PhysReg src, int offset, bool byte) {
        const char* reg = registerName(src);
        const char* op = byte ? "sb" : "sw";

        if (offset >= -2048 && offset <= 2047) {
            *out_ << "\t" << op << " " << reg << ", " << offset << "(sp)\n";
        } else {
            PhysReg temp = src == PhysReg::T3 ? PhysReg::T2 : PhysReg::T3;
            const char* temp_name = registerName(temp);

            *out_ << "\tli " << temp_name << ", " << offset << "\n";
            *out_ << "\tadd " << temp_name << ", sp, " << temp_name << "\n";
            *out_ << "\t" << op << " " << reg << ", 0(" << temp_name << ")\n";
        }
    }

    // 读取IRValue的值到指定寄存器
    void CodeGenerator::loadValue(const ir::IRValue& value, PhysReg dst) {
        const char* reg = registerName(dst);

        switch (value.kind) {
            case ir::IRValueKind::IntegerConstant:
                *out_ << "\tli " << reg << ", " << value.integer << "\n";
                return;

            case ir::IRValueKind::Null:
            case ir::IRValueKind::ZeroInitializer:
            case ir::IRValueKind::Undef:
                *out_ << "\tli " << reg << ", 0\n";
                return;

            case ir::IRValueKind::Global:
                *out_ << "\tla " << reg << ", " << value.name << "\n";
                return;

            case ir::IRValueKind::Temporary: // 分为三种不同存储方式
            case ir::IRValueKind::Parameter: {
                const ValueLocation& location = frame_.values.at(value.id);

                if (location.kind == LocationKind::Register) {
                    if (location.reg != dst) {
                        *out_ << "\tmv " << reg << ", " << registerName(location.reg) << "\n";
                    }

                } else if (location.kind == LocationKind::Alloca) {
                    // Alloca读取的就是对象地址
                    stackAddress(dst, location.offset);
                } else {
                    // SSA需要通过地址访问
                    if (isAggregateType(value.type)) {
                        throw std::runtime_error(
                            "Aggregate value must be accessed by address"
                        );
                    }

                    stackLoad(dst, location.offset, value.type.kind == ir::IRTypeKind::Integer && value.type.bits <= 8);
                }
                return;
            }
        }
    }

    // 将指定寄存器中的值保存到 IRValue 对应的位置
    void CodeGenerator::saveValue(const ir::IRValue& value, PhysReg src) {
        const char* reg = registerName(src);

        if (value.kind != ir::IRValueKind::Temporary && value.kind != ir::IRValueKind::Parameter) {
            throw std::runtime_error("Invalid destination IRValue");
        }

        const ValueLocation& location = frame_.values.at(value.id);

        if (location.kind == LocationKind::Register) {
            if (location.reg != src) {
                *out_ << "\tmv " << registerName(location.reg)
                    << ", " << reg << "\n";
            }
        } else if (location.kind == LocationKind::Stack) {
            if (isAggregateType(value.type)) {
                throw std::runtime_error(
                    "Aggregate value requires memory copy"
                );
            }

            stackStore(src, location.offset, value.type.kind == ir::IRTypeKind::Integer && value.type.bits <= 8);
        }
    }

    // 获取IRValue对象的地址
    void CodeGenerator::loadValueAddress(
        const ir::IRValue& value,
        PhysReg dst
    ) {
        if (value.kind == ir::IRValueKind::Global) {
            *out_ << "\tla " << registerName(dst)
                << ", " << value.name << "\n";
            return;
        }

        if (value.kind != ir::IRValueKind::Temporary &&  value.kind != ir::IRValueKind::Parameter) {
            throw std::runtime_error("Value has no address");
        }

        const ValueLocation& location = frame_.values.at(value.id);

        if (location.kind == LocationKind::Alloca) {
            stackAddress(dst, location.offset);
        } else if (value.type.kind == ir::IRTypeKind::Pointer) {
            loadValue(value, dst);//指针值本身就是地址
        } else if (location.kind == LocationKind::Stack && isAggregateType(value.type)) {
            stackAddress(dst, location.offset);
        } else {
            throw std::runtime_error("Value is not addressable");
        }
    }

    // 基本块标签需要带上函数名，避免不同函数的 bb0 重名
    std::string blockLabel(const ir::IRFunction& function, ir::BlockId id) {
        return ".L" + function.name + "_bb" + std::to_string(id);
    }

    // 下面是框架函数
    // 从整个 IRModule 开始生成汇编
    void CodeGenerator::generate(std::ostream& out) {
        out_ = &out;

        generateGlobals();

        for (const ir::IRFunction& function : module_.functions) {
            generateFunction(function);
        }

        out_ = nullptr;
    }

    // 生成模块中的全局变量
    void CodeGenerator::generateGlobals() {
        for (const ir::IRGlobal& global : module_.globals) {
            if (global.is_constant) {
                *out_ << "\t.section .rodata\n";
            } else {
                *out_ << "\t.data\n";
            }

            *out_ << "\t.balign " << alignOf(global.type) << "\n";
            *out_ << "\t.globl " << global.name << "\n";
            *out_ << global.name << ":\n";

            const std::size_t size = sizeOf(global.type);

            switch (global.initializer.kind) {
                case ir::IRValueKind::IntegerConstant:
                    switch (size) {
                        case 1:
                            *out_ << "\t.byte " << global.initializer.integer << "\n";
                            break;
                        case 2:
                            *out_ << "\t.half " << global.initializer.integer << "\n";
                            break;
                        case 4:
                            *out_ << "\t.word " << global.initializer.integer << "\n";
                            break;
                        case 8:
                            *out_ << "\t.dword " << global.initializer.integer << "\n";
                            break;
                        default:
                            throw std::runtime_error("Unknown global initializer");
                    }
                    break;

                case ir::IRValueKind::Global:
                    *out_ << "\t.word " << global.initializer.name << "\n";
                    break;

                case ir::IRValueKind::Null:
                case ir::IRValueKind::ZeroInitializer:
                case ir::IRValueKind::Undef:
                case ir::IRValueKind::None:
                    *out_ << "\t.zero " << size << "\n";
                    break;

                default:
                    throw std::runtime_error("Unknown global initializer");
            }
        }
    }

    // 生成一个函数，先建立栈帧，然后逐个生成基本块
    void CodeGenerator::generateFunction(const ir::IRFunction& function) {
        if (function.is_declaration) return;

        function_ = &function;

        buildFrame(function);

        *out_ << "\n.text\n";
        *out_ << "\t.globl " << function.name << "\n";
        *out_ << function.name << ":\n";

        enterFunction();
        initializeParameters();

        for (const ir::IRBasicBlock& block : function.blocks) {
            generateBlock(block);
        }
    }

    // 生成一个基本块，先输出标签，然后依次翻译指令
    void CodeGenerator::generateBlock(const ir::IRBasicBlock& block) {
        *out_ << blockLabel(*function_, block.id) << ":\n";

        for (const ir::IRInstruction& inst : block.instructions) {
            generateInstruction(inst);
        }
    }

    // 根据IR类型，分发到对应的汇编生成函数
    void CodeGenerator::generateInstruction(const ir::IRInstruction& inst) {
        switch (inst.opcode) {
            case ir::IROpcode::Add:
            case ir::IROpcode::Sub:
            case ir::IROpcode::Mul:
            case ir::IROpcode::SDiv:
            case ir::IROpcode::UDiv:
            case ir::IROpcode::SRem:
            case ir::IROpcode::URem:
            case ir::IROpcode::And:
            case ir::IROpcode::Or:
            case ir::IROpcode::Xor:
            case ir::IROpcode::Shl:
            case ir::IROpcode::LShr:
            case ir::IROpcode::AShr:
                emitBinary(inst);
                break;

            case ir::IROpcode::ICmp:
                emitICmp(inst);
                break;

            case ir::IROpcode::Trunc:
            case ir::IROpcode::ZExt:
            case ir::IROpcode::SExt:
            case ir::IROpcode::BitCast:
            case ir::IROpcode::PtrToInt:
            case ir::IROpcode::IntToPtr:
                emitCast(inst);
                break;

            case ir::IROpcode::Load:
                emitLoad(inst);
                break;

            case ir::IROpcode::Store:
                emitStore(inst);
                break;

            case ir::IROpcode::GetElementPtr:
                emitGEP(inst);
                break;

            case ir::IROpcode::Call:
                emitCall(inst);
                break;

            case ir::IROpcode::Br:
            case ir::IROpcode::CondBr:
                emitBranch(inst);
                break;

            case ir::IROpcode::Ret:
                emitReturn(inst);
                break;

            case ir::IROpcode::Alloca:// Alloca在build栈帧的时候已经分配
                break;

            case ir::IROpcode::Phi:
                throw std::runtime_error("Phi should be eliminated before codegen");

            case ir::IROpcode::Unreachable:
                *out_ << "\tebreak\n";
                break;

            case ir::IROpcode::ExtractValue:
            case ir::IROpcode::InsertValue:
            case ir::IROpcode::Select:
                throw std::runtime_error("Instruction not implemented yet");
        }
    }

    // 具体将每种情况翻译成汇编的函数
    // 根据类型读取指令
    const char* loadOpcode(const ir::IRType& type) {
        if (type.kind == ir::IRTypeKind::Pointer) return "lw";

        if (type.kind == ir::IRTypeKind::Integer) {
            switch (type.bits) {
                case 1:
                case 8: return "lbu";
                case 16: return "lhu";
                case 32: return "lw";
            }
        }

        throw std::runtime_error("Unknown load type");
    }

    // 根据类型写入指令
    const char* storeOpcode(const ir::IRType& type) {
        if (type.kind == ir::IRTypeKind::Pointer) return "sw";

        if (type.kind == ir::IRTypeKind::Integer) {
            switch (type.bits) {
                case 1: return "sb";
                case 8: return "sb";
                case 16: return "sh";
                case 32: return "sw";
            }
        }
        throw std::runtime_error("Unknown store type");
    }

    // 将二元运算翻译为对应的RISC-V
    void CodeGenerator::emitBinary(const ir::IRInstruction& inst) {
        loadValue(inst.operands[0], PhysReg::T0);
        loadValue(inst.operands[1], PhysReg::T1);

        const char* op = nullptr;
        switch (inst.opcode) {
            case ir::IROpcode::Add:
                op = "add";
                break;
            case ir::IROpcode::Sub:
                op = "sub";
                break;
            case ir::IROpcode::Mul:
                op = "mul";
                break;
            case ir::IROpcode::SDiv:
                op = "div";
                break;
            case ir::IROpcode::UDiv:
                op = "divu";
                break;
            case ir::IROpcode::SRem:
                op = "rem";
                break;
            case ir::IROpcode::URem:
                op = "remu";
                break;
            case ir::IROpcode::And:
                op = "and";
                break;
            case ir::IROpcode::Or:
                op = "or";
                break;
            case ir::IROpcode::Xor:
                op = "xor";
                break;
            case ir::IROpcode::Shl:
                op = "sll";
                break;
            case ir::IROpcode::LShr:
                op = "srl";
                break;
            case ir::IROpcode::AShr:
                op = "sra";
                break;
            default:
                throw std::runtime_error("Invalid binary opcode");
        }
        *out_ << "\t" << op << " t2, t0, t1\n";

        saveValue(inst.result, PhysReg::T2);
    }

    // 将整数比较转换为RISC-V
    void CodeGenerator::emitICmp(const ir::IRInstruction& inst) {
        loadValue(inst.operands[0], PhysReg::T0);
        loadValue(inst.operands[1], PhysReg::T1);

        switch (inst.predicate) {
            case ir::IRPredicate::EQ:
                *out_ << "\txor t2, t0, t1\n";
                *out_ << "\tseqz t2, t2\n";
                break;

            case ir::IRPredicate::NE:
                *out_ << "\txor t2, t0, t1\n";
                *out_ << "\tsnez t2, t2\n";
                break;

            case ir::IRPredicate::SLT:
                *out_ << "\tslt t2, t0, t1\n";
                break;

            case ir::IRPredicate::SLE:
                *out_ << "\tslt t2, t1, t0\n";
                *out_ << "\txori t2, t2, 1\n";
                break;

            case ir::IRPredicate::SGT:
                *out_ << "\tslt t2, t1, t0\n";
                break;

            case ir::IRPredicate::SGE:
                *out_ << "\tslt t2, t0, t1\n";
                *out_ << "\txori t2, t2, 1\n";
                break;

            case ir::IRPredicate::ULT:
                *out_ << "\tsltu t2, t0, t1\n";
                break;

            case ir::IRPredicate::ULE:
                *out_ << "\tsltu t2, t1, t0\n";
                *out_ << "\txori t2, t2, 1\n";
                break;

            case ir::IRPredicate::UGT:
                *out_ << "\tsltu t2, t1, t0\n";
                break;

            case ir::IRPredicate::UGE:
                *out_ << "\tsltu t2, t0, t1\n";
                *out_ << "\txori t2, t2, 1\n";
                break;
        }

        saveValue(inst.result, PhysReg::T2);
    }

    // 生成整数或指针转换
    void CodeGenerator::emitCast(const ir::IRInstruction& inst) {
        const ir::IRType& source_type = inst.operands[0].type;
        const ir::IRType& target_type = inst.result.type;

        loadValue(inst.operands[0], PhysReg::T0);

        switch (inst.opcode) {
            case ir::IROpcode::Trunc: {
                unsigned bits = target_type.bits;

                if (bits < 32) {
                    unsigned mask = (1u << bits) - 1;

                    if (mask <= 2047) {// 立即数小于12位
                        *out_ << "\tandi t2, t0, " << mask << "\n";
                    } else {
                        *out_ << "\tli t1, " << mask << "\n";
                        *out_ << "\tand t2, t0, t1\n";
                    }
                } else {
                    *out_ << "\tmv t2, t0\n";
                }
                break;
            }

            case ir::IROpcode::ZExt: {
                unsigned bits = source_type.bits;

                if (bits < 32) {
                    unsigned mask = (1u << bits) - 1;

                    if (mask <= 2047) {
                        *out_ << "\tandi t2, t0, " << mask << "\n";
                    } else {
                        *out_ << "\tli t1, " << mask << "\n";
                        *out_ << "\tand t2, t0, t1\n";
                    }
                } else {
                    *out_ << "\tmv t2, t0\n";
                }
                break;
            }

            case ir::IROpcode::SExt: {
                unsigned bits = source_type.bits;

                if (bits < 32) {
                    unsigned shift = 32 - bits;
                    *out_ << "\tslli t2, t0, " << shift << "\n";
                    *out_ << "\tsrai t2, t2, " << shift << "\n";
                } else {
                    *out_ << "\tmv t2, t0\n";
                }
                break;
            }

            case ir::IROpcode::BitCast:
            case ir::IROpcode::PtrToInt:
            case ir::IROpcode::IntToPtr:
                *out_ << "\tmv t2, t0\n";
                break;

            default:
                throw std::runtime_error("Invalid cast opcode");
        }

        saveValue(inst.result, PhysReg::T2);
    }

    // 从内存中读取数据，并保存为 SSA
    void CodeGenerator::emitLoad(const ir::IRInstruction& inst) {

        // 聚合类型需要复制到SSA对应的栈槽
        if (isAggregateType(inst.result.type)) {
            loadValue(inst.operands[0], PhysReg::T0);
            loadValueAddress(inst.result, PhysReg::T1);

            copyBytes(PhysReg::T1, PhysReg::T0, sizeOf(inst.result.type));
            return;
        }

        // 标量直接读取到寄存器
        loadValue(inst.operands[0], PhysReg::T0);

        const char* op = loadOpcode(inst.result.type);
        *out_ << "\t" << op << " t1, 0(t0)\n";

        if (inst.result.type.kind == ir::IRTypeKind::Integer && inst.result.type.bits == 1) {
            *out_ << "\tandi t1, t1, 1\n";
        }

        saveValue(inst.result, PhysReg::T1);
    }


    
    // 将一个 SSA 值写入指针指向的内存
    void CodeGenerator::emitStore(const ir::IRInstruction& inst) {
        const ir::IRValue& value = inst.operands[0];
        const ir::IRValue& address = inst.operands[1];

        loadValue(address, PhysReg::T0);

        // 聚合类型需要将整个对象复制到目标地址
        if (isAggregateType(value.type)) {
            loadValueAddress(value, PhysReg::T1);

            copyBytes(PhysReg::T0, PhysReg::T1, sizeOf(value.type));
            return;
        }

        loadValue(value, PhysReg::T1);

        if (value.type.kind == ir::IRTypeKind::Integer && value.type.bits == 1) {
            *out_ << "\tandi t1, t1, 1\n";
        }

        const char* op = storeOpcode(value.type);
        *out_ << "\t" << op << " t1, 0(t0)\n";
    }


    // 将跳转转换为分支指令
    void CodeGenerator::emitBranch(const ir::IRInstruction& inst) {
        if (inst.opcode == ir::IROpcode::Br) {
            *out_ << "\tj " << blockLabel(*function_, inst.targets[0]) << "\n";
        } else {

            loadValue(inst.operands[0], PhysReg::T0);

            *out_ << "\tbnez t0, " << blockLabel(*function_, inst.targets[0]) << "\n";

            *out_ << "\tj " << blockLabel(*function_, inst.targets[1]) << "\n";
        }
    }

    // 将函数返回值写入调用者提供的返回区，然后退出函数
    void CodeGenerator::emitReturn(const ir::IRInstruction& inst) {

        if (function_->return_type.kind != ir::IRTypeKind::Void) {

            if (isAggregateType(function_->return_type)) {

                // 获取返回对象和调用者提供的目标地址
                loadValueAddress(inst.operands[0], PhysReg::T0);
                stackLoad(PhysReg::T1, frame_.incoming_ret_offset, false);
                copyBytes(PhysReg::T1, PhysReg::T0, sizeOf(function_->return_type));

            }
            else if (isScalar(function_->return_type)) {

                loadValue(inst.operands[0], PhysReg::T0);
                stackLoad(PhysReg::T1, frame_.incoming_ret_offset, false);

                if (function_->return_type.kind == ir::IRTypeKind::Integer && function_->return_type.bits == 1) {
                    *out_ << "\tandi t0, t0, 1\n";
                }

                *out_ << "\t" << storeOpcode(function_->return_type) << " t0, 0(t1)\n";
            }
            else {
                throw std::runtime_error(
                    "Unsupported return type"
                );
            }
        }
        exitFunction();
    }


    void CodeGenerator::enterFunction() {

        // 分配栈帧
        if (frame_.frame_size <= 2047) {
            *out_ << "\taddi sp, sp, -" << frame_.frame_size << "\n";
        }
        else {
            *out_ << "\tli t0, " << frame_.frame_size << "\n";
            *out_ << "\tsub sp, sp, t0\n";
        }

        stackStore(PhysReg::RA, frame_.ra_offset, false);// 栈帧
        for (PhysReg reg : frame_.used_registers) {// s寄存器
            stackStore( reg, frame_.saved_register_offsets.at(reg), false );
        }
        stackStore(PhysReg::A0, frame_.incoming_args_offset, false);
        stackStore(PhysReg::A1, frame_.incoming_ret_offset, false);
    }

    
    void CodeGenerator::initializeParameters() {

        if (function_->parameters.empty()) {
            return;
        }

        std::size_t offset = 0;

        for (const ir::IRValue& parameter : function_->parameters) {

            offset = alignTo(offset, alignOf(parameter.type));

            if (parameter.type.kind == ir::IRTypeKind::Void) {
                continue;
            }

            // 每个参数都从调用者提供的缓冲区中读取
            stackLoad(PhysReg::T0, frame_.incoming_args_offset, false);

            if (isAggregateType(parameter.type)) {

                loadValueAddress(parameter, PhysReg::T1);

                // 将T0移动到当前参数的缓冲区
                if (offset <= 2047) {
                    *out_ << "\taddi t0, t0, " << offset << "\n";
                }
                else {
                    *out_ << "\tli t2, " << offset << "\n";
                    *out_ << "\tadd t0, t0, t2\n";
                }

                copyBytes(PhysReg::T1, PhysReg::T0, sizeOf(parameter.type));
            }
            else if (isScalar(parameter.type)) {

                // 标量直接读取
                const char* op = loadOpcode(parameter.type);

                if (offset <= 2047) {
                    *out_ << "\t" << op << " t1, " << offset << "(t0)\n";
                }
                else {
                    *out_ << "\tli t2, " << offset << "\n";
                    *out_ << "\tadd t2, t0, t2\n";
                    *out_ << "\t" << op << " t1, 0(t2)\n";
                }

                if (parameter.type.kind == ir::IRTypeKind::Integer && parameter.type.bits == 1) {
                    *out_ << "\tandi t1, t1, 1\n";
                }

                saveValue(parameter, PhysReg::T1);
            }
            else {
                throw std::runtime_error(
                    "Unsupported parameter type"
                );
            }

            offset += sizeOf(parameter.type);
        }
    }

    void CodeGenerator::exitFunction() {

        // 从栈恢复s寄存器
        for (auto it = frame_.used_registers.rbegin(); it != frame_.used_registers.rend(); ++it) {
            stackLoad(*it, frame_.saved_register_offsets.at(*it), false);
        }

        // 恢复返回地址
        stackLoad(PhysReg::RA, frame_.ra_offset, false);

        if (frame_.frame_size <= 2047) {
            *out_ << "\taddi sp, sp, " << frame_.frame_size << "\n";
        }
        else {
            *out_ << "\tli t0, " << frame_.frame_size << "\n";
            *out_ << "\tadd sp, sp, t0\n";
        }
        *out_ << "\tjalr zero, 0(ra)\n";
    }

    // GEP指令：头指针位置，移动多少个完整的对象，在最后一个对象第几个，例如说二维数组，第一个表示移动几个完整的第一维
    void CodeGenerator::emitGEP(const ir::IRInstruction& inst) {

        const ir::IRType* current_type = &inst.source_type;

        loadValue(inst.operands[0], PhysReg::T0);

        // 从第一个索引开始处理，按照整个对象的大小占位计算
        for (std::size_t i = 1; i < inst.operands.size(); ++i) {

            const ir::IRValue& index = inst.operands[i];

            if (i > 1) {// 按数组和结构体分类，结构体要先算对齐
                if (current_type->kind == ir::IRTypeKind::Array) {
                    current_type = current_type->element.get();
                }
                else if (current_type->kind == ir::IRTypeKind::NamedStruct ||
                        current_type->kind == ir::IRTypeKind::LiteralStruct) {

                    const std::vector<ir::IRType>& fields = fieldsOf(module_, *current_type);
                    std::size_t field_index = static_cast<std::size_t>(index.integer);
                    std::size_t offset = fieldOffset(*current_type, field_index);

                    if (offset != 0) {// 将字段偏移加到起始地址
                        if (offset <= 2047) {
                            *out_ << "\taddi t0, t0, " << offset << "\n";
                        }
                        else {
                            *out_ << "\tli t2, " << offset << "\n";
                            *out_ << "\tadd t0, t0, t2\n";
                        }
                    }

                    current_type = &fields[field_index];
                    continue;
                }
            }
            std::size_t stride = sizeOf(*current_type);

            // 常量索引直接计算偏移
            if (index.kind == ir::IRValueKind::IntegerConstant) {

                std::int64_t offset = index.integer * static_cast<std::int64_t>(stride);
                if (offset == 0) {
                    continue;
                }
                if (offset >= -2048 && offset <= 2047) {
                    *out_ << "\taddi t0, t0, " << offset << "\n";
                }
                else {
                    *out_ << "\tli t2, " << offset << "\n";
                    *out_ << "\tadd t0, t0, t2\n";
                }
            }
            // 动态索引需要运行时计算偏移，例如数组下标未定时，如a[i]，先读取i
            else {
                loadValue(index, PhysReg::T1);

                *out_ << "\tli t2, " << stride << "\n";
                *out_ << "\tmul t2, t1, t2\n";

                *out_ << "\tadd t0, t0, t2\n";
            }
        }
        saveValue(inst.result, PhysReg::T0);
    }

    // 将函数调用转换为RISC-V，其中外部函数先使用寄存器，然后使用栈空间，内部函数为了方便直接全部放在栈上
    void CodeGenerator::emitCall(const ir::IRInstruction& inst) {

        bool external = isExternalFunction(inst.callee.name);

        if (external) {

            const PhysReg argument_registers[] = {
                PhysReg::A0, PhysReg::A1, PhysReg::A2, PhysReg::A3,
                PhysReg::A4, PhysReg::A5, PhysReg::A6, PhysReg::A7
            };

            // 计算需要放在栈上的参数数量，每个占4字节，整个按16字节对齐
            const std::size_t stack_count = inst.operands.size() > 8 ? inst.operands.size() - 8 : 0;
            const std::size_t stack_size = alignTo(stack_count * 4, 16);

            // 前8个参数放入a0-a7
            for (std::size_t i = 0; i < std::min(inst.operands.size(), std::size_t(8)); ++i) {

                const ir::IRValue& argument = inst.operands[i];

                if (!isScalar(argument.type)) {
                    throw std::runtime_error(
                        "Aggregate external argument is not implemented yet"
                    );
                }

                PhysReg reg = argument_registers[i];
                loadValue(argument, reg);

                // bool只保留最低位
                if (argument.type.kind == ir::IRTypeKind::Integer && argument.type.bits == 1) {

                    const char* name = registerName(reg);
                    *out_ << "\tandi " << name  << ", " << name << ", 1\n";
                }
            }

            // 将第9个及以后的参数暂存到当前栈帧
            for (std::size_t i = 8; i < inst.operands.size(); ++i) {

                const ir::IRValue& argument = inst.operands[i];

                if (!isScalar(argument.type)) {
                    throw std::runtime_error(
                        "Aggregate external argument is not implemented yet"
                    );
                }

                loadValue(argument, PhysReg::T0);
                if (argument.type.kind == ir::IRTypeKind::Integer && argument.type.bits == 1) {
                    *out_ << "\tandi t0, t0, 1\n";
                }

                // 在临时缓冲区中保存一个完整的32位参数槽
                stackAddress(PhysReg::T1, frame_.outgoing_args_offset + static_cast<int>((i - 8) * 4));
                *out_ << "\tsw t0, 0(t1)\n";
            }

            // 间接调用需要提前保存函数指针
            if (inst.callee.kind != ir::IRValueKind::Global) {
                loadValue(inst.callee, PhysReg::T2);
            }

            // 为真正的栈参数调整sp
            if (stack_size != 0) {

                if (stack_size <= 2047) {
                    *out_ << "\taddi sp, sp, -" << stack_size << "\n";
                }
                else {
                    *out_ << "\tli t3, " << stack_size << "\n";
                    *out_ << "\tsub sp, sp, t3\n";
                }

                for (std::size_t i = 0; i < stack_count; ++i) {

                    // 调整sp指针后，原来的栈帧相对于新指针向上移动了stack_size
                    int source_offset = static_cast<int>(stack_size +frame_.outgoing_args_offset + i * 4);

                    int target_offset = static_cast<int>(i * 4);

                    stackLoad(PhysReg::T0, source_offset, false);

                    stackStore(PhysReg::T0, target_offset, false);
                }
            }

            // 执行函数调用
            if (inst.callee.kind == ir::IRValueKind::Global) {
                *out_ << "\tcall " << inst.callee.name << "\n";
            }
            else {
                *out_ << "\tjalr ra, 0(t2)\n";
            }

            // 恢复调用前的栈指针
            if (stack_size != 0) {

                if (stack_size <= 2047) {
                    *out_ << "\taddi sp, sp, " << stack_size << "\n";
                }
                else {
                    *out_ << "\tli t3, " << stack_size << "\n";
                    *out_ << "\tadd sp, sp, t3\n";
                }
            }

            // 外部函数返回值放在a0
            if (inst.has_result) {

                if (!isScalar(inst.result.type)) {
                    throw std::runtime_error(
                        "Aggregate external return is not implemented yet"
                    );
                }
                if (inst.result.type.kind == ir::IRTypeKind::Integer && inst.result.type.bits == 1) {
                    *out_ << "\tandi a0, a0, 1\n";
                }

                saveValue(inst.result, PhysReg::A0);
            }

            return;
        }

        // 内部函数使用自己的参数缓冲区 ABI
        std::size_t offset = 0;

        for (const ir::IRValue& argument : inst.operands) {

            if (argument.type.kind == ir::IRTypeKind::Void) {
                continue;
            }

            offset = alignTo(offset, alignOf(argument.type));

            if (isAggregateType(argument.type)) {//处理复合对象
                loadValueAddress(argument, PhysReg::T0);

                stackAddress(PhysReg::T1, frame_.outgoing_args_offset + static_cast<int>(offset));

                copyBytes(PhysReg::T1, PhysReg::T0, sizeOf(argument.type));
            }
            else if (isScalar(argument.type)) {

                loadValue(argument, PhysReg::T0);

                if (argument.type.kind == ir::IRTypeKind::Integer && argument.type.bits == 1) {
                    *out_ << "\tandi t0, t0, 1\n";
                }

                stackAddress(PhysReg::T1, frame_.outgoing_args_offset + static_cast<int>(offset));
                *out_ << "\t" << storeOpcode(argument.type) << " t0, 0(t1)\n";
            }
            else {
                throw std::runtime_error(
                    "Unsupported internal argument type"
                );
            }
            offset += sizeOf(argument.type);
        }

        // a0存参数缓冲区地址
        stackAddress(PhysReg::A0, frame_.outgoing_args_offset);

        // a1存返回值地址
        if (inst.has_result) {

            if (isAggregateType(inst.result.type)) {
                loadValueAddress(inst.result, PhysReg::A1);
            }
            else {
                const ValueLocation& location = frame_.values.at(inst.result.id);

                stackAddress(PhysReg::A1, location.offset);
            }
        }
        else {
            *out_ << "\tli a1, 0\n";
        }

        *out_ << "\tcall " << inst.callee.name << "\n";

    }
} 
