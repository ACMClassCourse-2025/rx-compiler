#include "rx/ir/mem2reg.hpp"

#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace rx::ir {

    namespace {

        enum class AccessKind {
            Load,
            Store
        };

        struct MemoryAccess {
            std::size_t block_index = 0;
            std::size_t instruction_index = 0;
            AccessKind kind = AccessKind::Load;
        };

        struct AllocaInfo {
            ValueId id = 0;
            IRType value_type;
            std::size_t block_index = 0;
            std::size_t instruction_index = 0;
            bool eligible = true;
            std::vector<MemoryAccess> accesses;
        };

        bool isScalarType(const IRType& type) {
            return type.kind == IRTypeKind::Integer ||
                type.kind == IRTypeKind::Pointer;
        }

        bool hasSameScalarType(const IRType& left, const IRType& right) {
            if (left.kind != right.kind) {
                return false;
            }

            if (left.kind == IRTypeKind::Integer) {
                return left.bits != 0 && left.bits == right.bits;
            }

            return left.kind == IRTypeKind::Pointer;
        }

        IRValue resolveReplacement(
            IRValue value,
            const std::unordered_map<ValueId, IRValue>& replacements
        ) {
            if (value.kind != IRValueKind::Temporary ||
                replacements.find(value.id) == replacements.end()) {
                return value;
            }

            std::unordered_set<ValueId> visited;

            while (value.kind == IRValueKind::Temporary) {
                auto it = replacements.find(value.id);
                if (it == replacements.end()) {
                    break;
                }

                // 合法的直线 SSA 替换不会形成环。
                if (!visited.insert(value.id).second) {
                    break;
                }

                value = it->second;
            }

            return value;
        }

        void replaceUses(
            IRFunction& function,
            const std::unordered_map<ValueId, IRValue>& replacements
        ) {
            for (IRBasicBlock& block : function.blocks) {
                for (IRInstruction& inst : block.instructions) {
                    for (IRValue& operand : inst.operands) {
                        operand = resolveReplacement(operand, replacements);
                    }

                    inst.callee = resolveReplacement(inst.callee, replacements);
                }
            }
        }

        void promoteFunction(IRFunction& function) {
            if (function.is_declaration || function.blocks.empty()) {
                return;
            }

            std::unordered_map<ValueId, AllocaInfo> allocas;
            std::vector<ValueId> alloca_order;

            // 收集可以考虑提升的标量 Alloca。
            for (std::size_t block_index = 0;
                 block_index < function.blocks.size();
                 ++block_index) {
                const IRBasicBlock& block = function.blocks[block_index];

                for (std::size_t instruction_index = 0;
                     instruction_index < block.instructions.size();
                     ++instruction_index) {
                    const IRInstruction& inst = block.instructions[instruction_index];

                    if (inst.opcode != IROpcode::Alloca ||
                        !inst.has_result ||
                        inst.result.kind != IRValueKind::Temporary ||
                        inst.result.type.kind != IRTypeKind::Pointer ||
                        !isScalarType(inst.source_type)) {
                        continue;
                    }

                    AllocaInfo info;
                    info.id = inst.result.id;
                    info.value_type = inst.source_type;
                    info.block_index = block_index;
                    info.instruction_index = instruction_index;

                    allocas.emplace(info.id, std::move(info));
                    alloca_order.push_back(inst.result.id);
                }
            }

            if (allocas.empty()) {
                return;
            }

            // 只允许 Alloca 地址直接用于同一基本块中的 Load 或 Store。
            // 任何 GEP、Call、Phi incoming 或其他地址使用都会使该 Alloca 保持原样。
            for (std::size_t block_index = 0;
                 block_index < function.blocks.size();
                 ++block_index) {
                const IRBasicBlock& block = function.blocks[block_index];

                for (std::size_t instruction_index = 0;
                     instruction_index < block.instructions.size();
                     ++instruction_index) {
                    const IRInstruction& inst = block.instructions[instruction_index];

                    auto inspectUse = [&](const IRValue& value,
                                          bool allowed,
                                          AccessKind kind) {
                        if (value.kind != IRValueKind::Temporary) {
                            return;
                        }

                        auto it = allocas.find(value.id);
                        if (it == allocas.end()) {
                            return;
                        }

                        AllocaInfo& info = it->second;

                        if (!allowed || info.block_index != block_index) {
                            info.eligible = false;
                            return;
                        }

                        if (kind == AccessKind::Load) {
                            if (!inst.has_result ||
                                inst.result.kind != IRValueKind::Temporary ||
                                !hasSameScalarType(inst.result.type, info.value_type)) {
                                info.eligible = false;
                                return;
                            }
                        }
                        else {
                            if (!hasSameScalarType(inst.operands[0].type, info.value_type)) {
                                info.eligible = false;
                                return;
                            }
                        }

                        info.accesses.push_back({
                            block_index,
                            instruction_index,
                            kind
                        });
                    };

                    if (inst.opcode == IROpcode::Load) {
                        for (std::size_t i = 0; i < inst.operands.size(); ++i) {
                            inspectUse(
                                inst.operands[i],
                                inst.operands.size() == 1 && i == 0,
                                AccessKind::Load
                            );
                        }
                    }
                    else if (inst.opcode == IROpcode::Store) {
                        for (std::size_t i = 0; i < inst.operands.size(); ++i) {
                            inspectUse(
                                inst.operands[i],
                                inst.operands.size() == 2 && i == 1,
                                AccessKind::Store
                            );
                        }
                    }
                    else {
                        for (const IRValue& operand : inst.operands) {
                            inspectUse(operand, false, AccessKind::Load);
                        }
                    }

                    inspectUse(inst.callee, false, AccessKind::Load);

                    for (const IRPhiIncoming& incoming : inst.incoming) {
                        inspectUse(incoming.value, false, AccessKind::Load);
                    }
                }
            }

            // Phi incoming 和分支条件属于控制流相关使用，第一版不处理。
            std::unordered_set<ValueId> control_flow_uses;

            for (const IRBasicBlock& block : function.blocks) {
                for (const IRInstruction& inst : block.instructions) {
                    if (inst.opcode == IROpcode::Phi) {
                        for (const IRPhiIncoming& incoming : inst.incoming) {
                            if (incoming.value.kind == IRValueKind::Temporary) {
                                control_flow_uses.insert(incoming.value.id);
                            }
                        }
                    }
                    else if (inst.opcode == IROpcode::Br ||
                             inst.opcode == IROpcode::CondBr) {
                        for (const IRValue& operand : inst.operands) {
                            if (operand.kind == IRValueKind::Temporary) {
                                control_flow_uses.insert(operand.id);
                            }
                        }
                    }
                }
            }

            std::vector<ValueId> promotable;

            // 检查每次读取前是否已经在本基本块中写入。
            for (ValueId id : alloca_order) {
                AllocaInfo& info = allocas.at(id);

                if (!info.eligible || info.accesses.empty()) {
                    continue;
                }

                bool initialized = false;
                bool has_load = false;
                bool has_store = false;

                for (const MemoryAccess& access : info.accesses) {
                    if (access.kind == AccessKind::Load) {
                        const IRInstruction& load =
                            function.blocks[access.block_index].instructions[
                                access.instruction_index
                            ];

                        if (control_flow_uses.count(load.result.id) != 0) {
                            info.eligible = false;
                            break;
                        }
                    }

                    if (access.instruction_index <= info.instruction_index) {
                        info.eligible = false;
                        break;
                    }

                    if (access.kind == AccessKind::Store) {
                        initialized = true;
                        has_store = true;
                    }
                    else {
                        if (!initialized) {
                            info.eligible = false;
                            break;
                        }

                        has_load = true;
                    }
                }

                if (info.eligible && has_load && has_store) {
                    promotable.push_back(id);
                }
            }

            if (promotable.empty()) {
                return;
            }

            std::vector<std::vector<bool>> erase_instructions;
            erase_instructions.reserve(function.blocks.size());

            for (const IRBasicBlock& block : function.blocks) {
                erase_instructions.emplace_back(
                    block.instructions.size(), false
                );
            }

            // 记录安全局部变量当前对应的 SSA 值。
            // key 是 Alloca 的 ValueId，value 是最近一次 Store 写入的 SSA 值。
            std::unordered_map<ValueId, IRValue> ssa_values;

            // 被删除的 Load 结果需要替换为对应的 SSA 值。
            std::unordered_map<ValueId, IRValue> replacements;

            for (ValueId id : promotable) {
                const AllocaInfo& info = allocas.at(id);
                erase_instructions[info.block_index][info.instruction_index] = true;

                for (const MemoryAccess& access : info.accesses) {
                    const IRInstruction& inst =
                        function.blocks[access.block_index].instructions[
                            access.instruction_index
                        ];

                    if (access.kind == AccessKind::Store) {
                        ssa_values[id] = inst.operands[0];
                        erase_instructions[access.block_index][
                            access.instruction_index
                        ] = true;
                    }
                    else {
                        replacements[inst.result.id] = ssa_values.at(id);
                        erase_instructions[access.block_index][
                            access.instruction_index
                        ] = true;
                    }
                }
            }

            // 将 Load 结果替换为当前 SSA 值；不改变任何控制流指令。
            replaceUses(function, replacements);

            // 删除已经提升的 Alloca、Load 和 Store。
            for (std::size_t block_index = 0;
                 block_index < function.blocks.size();
                 ++block_index) {
                IRBasicBlock& block = function.blocks[block_index];
                std::vector<IRInstruction> remaining;
                remaining.reserve(block.instructions.size());

                for (std::size_t instruction_index = 0;
                     instruction_index < block.instructions.size();
                     ++instruction_index) {
                    if (!erase_instructions[block_index][instruction_index]) {
                        remaining.push_back(std::move(block.instructions[instruction_index]));
                    }
                }

                block.instructions = std::move(remaining);
            }
        }

    } // namespace

    void promoteSafeAllocas(IRModule& module) {
        for (IRFunction& function : module.functions) {
            promoteFunction(function);
        }
    }

}
