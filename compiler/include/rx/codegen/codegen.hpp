#pragma once

#include <cstddef>
#include <ostream>
#include <string>
#include <unordered_map>
#include <vector>

#include "rx/ir/ir.hpp"

namespace rx::codegen {

    enum class PhysReg {// 物理寄存器
        Zero, RA, SP,//0，返回值，栈指针
        T0, T1, T2, T3,
        A0, A1, A2, A3, A4, A5, A6, A7,
        S1, S2, S3, S4, S5, S6, S7, S8, S9, S10, S11
    };

    enum class LocationKind { // 标签，判断一个SSA值存在什么地方
        Register,
        Stack,
        Alloca
    };

    struct ValueLocation { 
        LocationKind kind = LocationKind::Stack;
        PhysReg reg = PhysReg::S1; // 寄存器编号
        int offset = 0; // 变量在栈帧中的起始位置
        std::size_t size = 0; // 变量的大小
    };

    // 在翻译基本块之前分配栈空间
    struct FrameLayout {
        int frame_size = 0;// 整个函数所用的栈空间
        int ra_offset = 0; // 返回地址

        // 调用者提供的参数和返回，
        int incoming_args_offset = 0; 
        int incoming_ret_offset = 0;

        // 当前函数调用其它函数的使用参数
        int outgoing_args_offset = 0;
        std::size_t outgoing_args_size = 0;

        std::unordered_map<ir::ValueId, ValueLocation> values;// 用于追踪SSA

        // 需要保证函数进行过程中被调用者的s寄存器不变
        std::vector<PhysReg> used_registers; // 使用的s寄存器
        std::unordered_map<PhysReg, int> saved_register_offsets; // 原先寄存器的内容备份位置
    };

    class CodeGenerator {
    public:
        explicit CodeGenerator(const ir::IRModule& module);
        void generate(std::ostream& out);

    private:
        const ir::IRModule& module_;
        const ir::IRFunction* function_ = nullptr;
        std::ostream* out_ = nullptr;
        FrameLayout frame_;
        std::size_t copy_label_ = 0;// 判断复制了几次

        // 空间计算辅助函数
        std::size_t sizeOf(const ir::IRType& type) const;
        std::size_t alignOf(const ir::IRType& type) const;
        std::size_t fieldOffset(const ir::IRType& type, std::size_t index) const;

        // build栈帧
        void buildFrame(const ir::IRFunction& function);

        // 框架指令
        void generateGlobals();
        void generateFunction(const ir::IRFunction& function);
        void generateBlock(const ir::IRBasicBlock& block);
        void generateInstruction(const ir::IRInstruction& inst);

        
        // 与值相关的操作
        void loadValue(const ir::IRValue& value, PhysReg dst);
        void saveValue(const ir::IRValue& value, PhysReg src);
        void loadValueAddress(const ir::IRValue& value, PhysReg dst);

        
        void stackAddress(PhysReg dst, int offset);
        void stackLoad(PhysReg dst, int offset, bool byte);
        void stackStore(PhysReg src, int offset, bool byte);
        void copyBytes(PhysReg dst, PhysReg src, std::size_t size);

        // IRgenerator的语句
        void emitBinary(const ir::IRInstruction& inst);
        void emitICmp(const ir::IRInstruction& inst);
        void emitCast(const ir::IRInstruction& inst);
        void emitLoad(const ir::IRInstruction& inst);
        void emitStore(const ir::IRInstruction& inst);
        void emitGEP(const ir::IRInstruction& inst);
        void emitCall(const ir::IRInstruction& inst);
        void emitBranch(const ir::IRInstruction& inst);
        void emitReturn(const ir::IRInstruction& inst);

        // 函数入口与退出
        void enterFunction();
        void initializeParameters();
        void exitFunction();

        bool isExternalFunction(const std::string& name) const;// 判断是否为内部函数
    };

} 
