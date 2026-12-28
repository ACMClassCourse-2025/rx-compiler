#include "rx/ir/mem2reg.hpp"

#include <stdexcept>
#include <string>

namespace {

using namespace rx::ir;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

IRType integerType(unsigned bits = 32) {
    IRType type;
    type.kind = IRTypeKind::Integer;
    type.bits = bits;
    return type;
}

IRType pointerType() {
    IRType type;
    type.kind = IRTypeKind::Pointer;
    return type;
}

IRValue temporary(ValueId id, const IRType& type) {
    IRValue value;
    value.kind = IRValueKind::Temporary;
    value.type = type;
    value.id = id;
    return value;
}

IRValue integerConstant(std::int64_t value, unsigned bits = 32) {
    IRValue result;
    result.kind = IRValueKind::IntegerConstant;
    result.type = integerType(bits);
    result.integer = value;
    return result;
}

IRInstruction makeAlloca(const IRValue& address, const IRType& value_type) {
    IRInstruction inst;
    inst.opcode = IROpcode::Alloca;
    inst.has_result = true;
    inst.result = address;
    inst.source_type = value_type;
    return inst;
}

IRInstruction makeStore(const IRValue& value, const IRValue& address) {
    IRInstruction inst;
    inst.opcode = IROpcode::Store;
    inst.operands = {value, address};
    return inst;
}

IRInstruction makeLoad(const IRValue& result, const IRValue& address) {
    IRInstruction inst;
    inst.opcode = IROpcode::Load;
    inst.has_result = true;
    inst.result = result;
    inst.operands = {address};
    return inst;
}

void testStraightLinePromotion() {
    IRModule module;
    IRFunction function;
    function.name = "straight_line";

    IRBasicBlock block;
    block.id = 0;
    block.name = "entry";

    IRValue slot = temporary(0, pointerType());
    IRValue loaded = temporary(1, integerType());
    IRValue sum = temporary(2, integerType());

    block.instructions.push_back(makeAlloca(slot, integerType()));
    block.instructions.push_back(makeStore(integerConstant(10), slot));
    block.instructions.push_back(makeLoad(loaded, slot));

    IRInstruction add;
    add.opcode = IROpcode::Add;
    add.has_result = true;
    add.result = sum;
    add.operands = {loaded, integerConstant(1)};
    block.instructions.push_back(add);

    IRInstruction ret;
    ret.opcode = IROpcode::Ret;
    ret.operands = {sum};
    block.instructions.push_back(ret);

    function.blocks.push_back(block);
    module.functions.push_back(function);

    promoteSafeAllocas(module);

    const auto& instructions = module.functions[0].blocks[0].instructions;
    expect(instructions.size() == 2, "straight-line alloca/load/store were not removed");
    expect(instructions[0].opcode == IROpcode::Add, "computation instruction was changed");
    expect(
        instructions[0].operands[0].kind == IRValueKind::IntegerConstant &&
        instructions[0].operands[0].integer == 10,
        "load result was not replaced with the stored SSA value"
    );
    expect(instructions[1].opcode == IROpcode::Ret, "return instruction was removed");
}

void testMultipleStoresAndLoads() {
    IRModule module;
    IRFunction function;
    function.name = "multiple_stores";

    IRBasicBlock block;
    block.id = 0;
    block.name = "entry";

    IRValue slot = temporary(0, pointerType());
    IRValue first_load = temporary(1, integerType());
    IRValue second_load = temporary(2, integerType());

    block.instructions.push_back(makeAlloca(slot, integerType()));
    block.instructions.push_back(makeStore(integerConstant(10), slot));
    block.instructions.push_back(makeLoad(first_load, slot));
    block.instructions.push_back(makeStore(first_load, slot));
    block.instructions.push_back(makeLoad(second_load, slot));

    IRInstruction ret;
    ret.opcode = IROpcode::Ret;
    ret.operands = {second_load};
    block.instructions.push_back(ret);

    function.blocks.push_back(block);
    module.functions.push_back(function);

    promoteSafeAllocas(module);

    const auto& instructions = module.functions[0].blocks[0].instructions;
    expect(instructions.size() == 1, "multiple local accesses were not removed");
    expect(
        instructions[0].operands[0].kind == IRValueKind::IntegerConstant &&
        instructions[0].operands[0].integer == 10,
        "replacement chain was not resolved"
    );
}

void testCrossBlockAccessIsPreserved() {
    IRModule module;
    IRFunction function;
    function.name = "cross_block";

    IRBasicBlock entry;
    entry.id = 0;
    entry.name = "entry";

    IRBasicBlock next;
    next.id = 1;
    next.name = "next";

    IRValue slot = temporary(0, pointerType());
    IRValue loaded = temporary(1, integerType());

    entry.instructions.push_back(makeAlloca(slot, integerType()));
    entry.instructions.push_back(makeStore(integerConstant(10), slot));

    IRInstruction branch;
    branch.opcode = IROpcode::Br;
    branch.targets = {1};
    entry.instructions.push_back(branch);

    next.instructions.push_back(makeLoad(loaded, slot));

    IRInstruction ret;
    ret.opcode = IROpcode::Ret;
    ret.operands = {loaded};
    next.instructions.push_back(ret);

    function.blocks.push_back(entry);
    function.blocks.push_back(next);
    module.functions.push_back(function);

    promoteSafeAllocas(module);

    expect(
        module.functions[0].blocks[0].instructions.size() == 3,
        "cross-block alloca/store/branch should be preserved"
    );
    expect(
        module.functions[0].blocks[1].instructions.size() == 2,
        "cross-block load/return should be preserved"
    );
}

void testEscapingAddressIsPreserved() {
    IRModule module;
    IRFunction function;
    function.name = "escaping_address";

    IRBasicBlock block;
    block.id = 0;
    block.name = "entry";

    IRValue slot = temporary(0, pointerType());
    IRValue loaded = temporary(1, integerType());

    block.instructions.push_back(makeAlloca(slot, integerType()));
    block.instructions.push_back(makeStore(integerConstant(10), slot));

    IRInstruction call;
    call.opcode = IROpcode::Call;
    call.operands = {slot};
    block.instructions.push_back(call);

    block.instructions.push_back(makeLoad(loaded, slot));

    IRInstruction ret;
    ret.opcode = IROpcode::Ret;
    ret.operands = {loaded};
    block.instructions.push_back(ret);

    function.blocks.push_back(block);
    module.functions.push_back(function);

    promoteSafeAllocas(module);

    expect(
        module.functions[0].blocks[0].instructions.size() == 5,
        "an escaping alloca address should not be promoted"
    );
}

void testLoadBeforeStoreIsPreserved() {
    IRModule module;
    IRFunction function;
    function.name = "load_before_store";

    IRBasicBlock block;
    block.id = 0;
    block.name = "entry";

    IRValue slot = temporary(0, pointerType());
    IRValue loaded = temporary(1, integerType());

    block.instructions.push_back(makeAlloca(slot, integerType()));
    block.instructions.push_back(makeLoad(loaded, slot));
    block.instructions.push_back(makeStore(integerConstant(10), slot));

    IRInstruction ret;
    ret.opcode = IROpcode::Ret;
    ret.operands = {loaded};
    block.instructions.push_back(ret);

    function.blocks.push_back(block);
    module.functions.push_back(function);

    promoteSafeAllocas(module);

    expect(
        module.functions[0].blocks[0].instructions.size() == 4,
        "a load without a preceding local store should be preserved"
    );
}


void testBranchConditionUseIsPreserved() {
    IRModule module;
    IRFunction function;
    function.name = "branch_condition";

    IRBasicBlock entry;
    entry.id = 0;
    entry.name = "entry";

    IRBasicBlock yes;
    yes.id = 1;
    yes.name = "yes";

    IRBasicBlock no;
    no.id = 2;
    no.name = "no";

    IRValue slot = temporary(0, pointerType());
    IRValue condition = temporary(1, integerType(1));

    entry.instructions.push_back(makeAlloca(slot, integerType(1)));
    entry.instructions.push_back(makeStore(integerConstant(1, 1), slot));
    entry.instructions.push_back(makeLoad(condition, slot));

    IRInstruction branch;
    branch.opcode = IROpcode::CondBr;
    branch.operands = {condition};
    branch.targets = {1, 2};
    entry.instructions.push_back(branch);

    IRInstruction yes_ret;
    yes_ret.opcode = IROpcode::Ret;
    yes.instructions.push_back(yes_ret);

    IRInstruction no_ret;
    no_ret.opcode = IROpcode::Ret;
    no.instructions.push_back(no_ret);

    function.blocks = {entry, yes, no};
    module.functions.push_back(function);

    promoteSafeAllocas(module);

    expect(
        module.functions[0].blocks[0].instructions.size() == 4,
        "a value used directly by a conditional branch should not be promoted"
    );
}

void testPhiIncomingUseIsPreserved() {
    IRModule module;
    IRFunction function;
    function.name = "phi_incoming";

    IRBasicBlock entry;
    entry.id = 0;
    entry.name = "entry";

    IRBasicBlock merge;
    merge.id = 1;
    merge.name = "merge";

    IRValue slot = temporary(0, pointerType());
    IRValue loaded = temporary(1, integerType());
    IRValue phi_value = temporary(2, integerType());

    entry.instructions.push_back(makeAlloca(slot, integerType()));
    entry.instructions.push_back(makeStore(integerConstant(10), slot));
    entry.instructions.push_back(makeLoad(loaded, slot));

    IRInstruction branch;
    branch.opcode = IROpcode::Br;
    branch.targets = {1};
    entry.instructions.push_back(branch);

    IRInstruction phi;
    phi.opcode = IROpcode::Phi;
    phi.has_result = true;
    phi.result = phi_value;
    phi.incoming = {{loaded, 0}};
    merge.instructions.push_back(phi);

    IRInstruction ret;
    ret.opcode = IROpcode::Ret;
    ret.operands = {phi_value};
    merge.instructions.push_back(ret);

    function.blocks = {entry, merge};
    module.functions.push_back(function);

    promoteSafeAllocas(module);

    expect(
        module.functions[0].blocks[0].instructions.size() == 4,
        "a load used by a phi incoming should not be promoted"
    );
    expect(
        module.functions[0].blocks[1].instructions[0].incoming[0].value.id == loaded.id,
        "phi incoming should remain unchanged"
    );
}

} // namespace

int main() {
    testStraightLinePromotion();
    testMultipleStoresAndLoads();
    testCrossBlockAccessIsPreserved();
    testEscapingAddressIsPreserved();
    testLoadBeforeStoreIsPreserved();
    testBranchConditionUseIsPreserved();
    testPhiIncomingUseIsPreserved();
    return 0;
}
