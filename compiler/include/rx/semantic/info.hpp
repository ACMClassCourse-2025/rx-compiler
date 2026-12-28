
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "rx/ast/node.hpp"
#include "rx/ast/operator.hpp"
#include "rx/ast/item.hpp"
#include "rx/semantic/type.hpp"
#include "rx/semantic/constevaluator.hpp"

namespace rx::semantic {

    // 定义语义阶段使用的各种编号，供 Checker 保存结果、Generator 查找对象。

    using NodeId = ast::NodeId;
    using BindingId = std::size_t;
    using FunctionSymbolId = std::size_t;
    using StructId = std::size_t;
    using ConstantId = std::size_t;
    using LoopId = std::size_t;

    static const BindingId InvalidBindingId = static_cast<BindingId>(-1);
    static const FunctionSymbolId InvalidFunctionSymbolId = static_cast<FunctionSymbolId>(-1);
    static const StructId InvalidStructId = static_cast<StructId>(-1);
    static const ConstantId InvalidConstantId = static_cast<ConstantId>(-1);
    static const LoopId InvalidLoopId = static_cast<LoopId>(-1);
    static const std::size_t InvalidArgumentIndex = static_cast<std::size_t>(-1);

    // 1.保存变量绑定、函数声明与参数、结构体字段、常量以及路径
    // 供 generatePath、generateFunction、generateStruct 和 generateCall 查找

    enum class BindingKind {
        Local,
        Parameter,
        Receiver
    };

    struct BindingInfo {// 变量信息
        BindingId id = InvalidBindingId;
        NodeId declaration_node = ast::InvalidNodeId;
        std::string name;
        Type type;
        FunctionSymbolId owner_function = InvalidFunctionSymbolId;
        BindingKind kind = BindingKind::Local;
        bool mutable_binding = false;
    };

    struct FunctionInfo {// 函数信息
        FunctionSymbolId id = InvalidFunctionSymbolId;
        NodeId declaration_node = ast::InvalidNodeId;
        std::string name;
        StructId owner_struct_id = InvalidStructId;
        Type return_type;
        std::vector<BindingId> parameter_bindings;
        std::vector<Type> parameter_types;
        bool has_receiver = false;
        ast::ReceiverKind receiver_kind = ast::ReceiverKind::Value;
        Type receiver_type;
    };

    struct StructFieldInfo {// 结构体字段信息
        NodeId declaration_node = ast::InvalidNodeId;
        std::string name;
        Type type;
        std::size_t index = 0;
    };

    struct StructInfo {// 结构体信息
        StructId id = InvalidStructId;
        NodeId declaration_node = ast::InvalidNodeId;
        std::string name;
        std::vector<StructFieldInfo> fields;
    };

    struct ConstantInfo {// 常量信息
        ConstantId id = InvalidConstantId;
        NodeId declaration_node = ast::InvalidNodeId;
        std::string name;
        StructId owner_struct_id = InvalidStructId;
        Type type;
        ConstValue value;
        bool has_value = false;
    };

    // 区分路径指向变量、常量还是函数
    enum class PathResolutionKind {
        Binding,
        Constant,
        AssociatedConstant,
        Function
    };

    struct PathResolution {// 路径对应的符号编号
        PathResolutionKind kind = PathResolutionKind::Binding;
        BindingId binding_id = InvalidBindingId;
        ConstantId constant_id = InvalidConstantId;
        FunctionSymbolId function_id = InvalidFunctionSymbolId;
        StructId owner_struct_id = InvalidStructId;
    };

    class SymbolInfo {
    public:
        // 保存变量信息并关联声明节点
        void setBinding(NodeId node, const BindingInfo& info) {
            bindings_[info.id] = info;
            binding_nodes_[node] = info.id;
        }

        // 将变量引用关联到已有编号
        void bindBinding(NodeId node, BindingId id) {
            binding_nodes_[node] = id;
        }

        // 根据声明或引用节点取得变量编号
        BindingId getBindingId(NodeId node) const {
            return binding_nodes_.at(node);
        }

        // 根据编号读取变量类型、可变性和所属函数
        const BindingInfo& getBinding(BindingId id) const {
            return bindings_.at(id);
        }

        // 通过AST节点读取变量信息
        const BindingInfo& getBindingByNode(NodeId node) const {
            return getBinding(getBindingId(node));
        }

        bool hasBinding(NodeId node) const {
            return binding_nodes_.find(node) != binding_nodes_.end();
        }

        // 保存函数并关联声明节点
        void setFunction(const FunctionInfo& info) {
            functions_[info.id] = info;
            function_nodes_[info.declaration_node] = info.id;
        }

        // 将其他引用节点关联到已保存的函数
        void bindFunction(NodeId node, FunctionSymbolId id) {
            function_nodes_[node] = id;
        }

        // 通过函数声明或引用节点取得函数编号
        FunctionSymbolId getFunctionId(NodeId node) const {
            return function_nodes_.at(node);
        }

        const FunctionInfo& getFunction(FunctionSymbolId id) const {
            return functions_.at(id);
        }

        // 先找函数编号，再读取签名和参数信息
        const FunctionInfo& getFunctionByNode(NodeId node) const {
            return getFunction(getFunctionId(node));
        }

        bool hasFunction(NodeId node) const {
            return function_nodes_.find(node) != function_nodes_.end();
        }

        // 同时记录结构体编号、声明节点和名称
        void setStruct(const StructInfo& info) {
            structs_[info.id] = info;
            struct_nodes_[info.declaration_node] = info.id;
            structs_by_name_[info.name] = info.id;
        }

        StructId getStructId(NodeId node) const {
            return struct_nodes_.at(node);
        }

        // 通过结构体名称找到已分配的StructId
        StructId getStructIdByName(const std::string& name) const {
            return structs_by_name_.at(name);
        }

        const StructInfo& getStruct(StructId id) const {
            return structs_.at(id);
        }

        // 通过声明节点读取结构体字段信息
        const StructInfo& getStructByNode(NodeId node) const {
            return getStruct(getStructId(node));
        }

        bool hasStruct(NodeId node) const {
            return struct_nodes_.find(node) != struct_nodes_.end();
        }

        bool hasStruct(const std::string& name) const {
            return structs_by_name_.find(name) != structs_by_name_.end();
        }

        // 保存常量信息
        void setConstant(const ConstantInfo& info) {
            constants_[info.id] = info;
            constant_nodes_[info.declaration_node] = info.id;
        }

        // 通过声明节点找到常量编号
        ConstantId getConstantId(NodeId node) const {
            return constant_nodes_.at(node);
        }

        // 根据常量编号取得编译期结果
        const ConstantInfo& getConstant(ConstantId id) const {
            return constants_.at(id);
        }

        bool hasConstant(NodeId node) const {
            return constant_nodes_.find(node) != constant_nodes_.end();
        }

        // 保存PathExpr最终解析到的符号
        void setPathResolution(NodeId node, const PathResolution& resolution) {
            paths_[node] = resolution;
        }

        // 直接读取路径对应的对象类别和编号
        const PathResolution& getPathResolution(NodeId node) const {
            return paths_.at(node);
        }

        bool hasPathResolution(NodeId node) const {
            return paths_.find(node) != paths_.end();
        }

    private:
        // 节点映射保存声明和引用的编号，编号映射保存对象的详细信息
        std::unordered_map<NodeId, BindingId> binding_nodes_;
        std::unordered_map<BindingId, BindingInfo> bindings_;

        std::unordered_map<NodeId, FunctionSymbolId> function_nodes_;
        std::unordered_map<FunctionSymbolId, FunctionInfo> functions_;

        std::unordered_map<NodeId, StructId> struct_nodes_;
        std::unordered_map<StructId, StructInfo> structs_;
        std::unordered_map<std::string, StructId> structs_by_name_;

        std::unordered_map<NodeId, ConstantId> constant_nodes_;
        std::unordered_map<ConstantId, ConstantInfo> constants_;

        std::unordered_map<NodeId, PathResolution> paths_;
    };


    // 2.保存每个表达式的类型、值类别和可变性
    // 供 generateExpr、emitPlace 判断生成普通值还是地址

    // 区分普通值、存储位置、Unit和Never
    enum class ExprValueKind {
        Value,
        Place,
        Unit,
        Never
    };

    struct ExprInfo {// 表达式结果
        Type type;
        ExprValueKind value_kind = ExprValueKind::Value;
        bool mutable_place = false;
        bool mutable_access_blocked = false;
    };

    class ExpressionInfo {
    public:
        // 保存每个表达式检查后的类型、值类别和可变性
        void set(NodeId node, const ExprInfo& info) {
            expressions_[node] = info;
        }

        // Generator直接取得结果，不再自行判断是否为Place
        const ExprInfo& get(NodeId node) const {
            return expressions_.at(node);
        }

        bool has(NodeId node) const {
            return expressions_.find(node) != expressions_.end();
        }

    private:
        std::unordered_map<NodeId, ExprInfo> expressions_;
    };


    // 3.保存自动解引用、自动借用等隐式调整及调整前后的类型
    // 供 generateUnary、generateBinary、generateCall、emitPlace 等直接执行转换

    // 隐式调整的具体操作
    enum class AdjustmentKind {
        Deref,
        BorrowShared,
        BorrowMutable,
        MutToShared
    };

    // 标记调整发生在哪个操作数上
    enum class AdjustmentRole {
        UnaryOperand,
        BinaryLeft,
        BinaryRight,
        AssignmentValue,
        LetInitializer,
        BlockTail,
        ReturnValue,
        BreakValue,
        CallArgument,
        MethodReceiver,
        FieldBase,
        IndexBase,
        IndexValue,
        ArrayElement,
        ArrayRepeatElement,
        StructFieldValue,
        IfThenValue,
        IfElseValue
    };

    struct AdjustmentStep {// 一次隐式调整
        AdjustmentKind kind;
        Type source_type;
        Type target_type;
    };

    struct AdjustmentPlan {// 一个操作数的完整调整步骤
        NodeId expression_node = ast::InvalidNodeId;
        AdjustmentRole role = AdjustmentRole::UnaryOperand;
        std::size_t index = 0;
        Type source_type;
        Type target_type;
        std::vector<AdjustmentStep> steps;// 调整按照先后次序存入vec中
    };

    class AdjustmentInfo {
    public:
        // 同一role和index只保留一份方案，重复写入时覆盖原记录
        void setPlan(NodeId owner, const AdjustmentPlan& plan) {
            std::vector<AdjustmentPlan>& plans = adjustments_[owner];

            for (std::size_t i = 0; i < plans.size(); ++i) {
                if (plans[i].role == plan.role && plans[i].index == plan.index) {
                    plans[i] = plan;
                    return;
                }
            }

            plans.push_back(plan);
        }

        // 按父节点、role和index定位操作数，找不到返回nullptr
        const AdjustmentPlan* findPlan(
            NodeId owner,
            AdjustmentRole role,
            std::size_t index = 0
        ) const {
            auto it = adjustments_.find(owner);
            if (it == adjustments_.end()) return nullptr;

            for (const auto& plan : it->second) {
                if (plan.role == role && plan.index == index) return &plan;
            }

            return nullptr;
        }

        // 取得一个父节点下所有操作数的调整方案
        const std::vector<AdjustmentPlan>& getPlans(NodeId owner) const {
            return adjustments_.at(owner);
        }

        bool hasPlans(NodeId owner) const {
            return adjustments_.find(owner) != adjustments_.end();
        }

    private:
        // 同一父节点的不同操作数共用一组方案，各方案的steps按执行顺序保存
        std::unordered_map<NodeId, std::vector<AdjustmentPlan>> adjustments_;
    };


    // 4.保存一元、二元、赋值和类型转换的实际运算类型、结果类型等
    // 供 generateUnary、generateBinary、generateAssignment 和 generateCast 选择指令

    // 区分普通值比较和derive生成的比较
    enum class EqualityKind {
        Scalar,
        DerivedPartialEq
    };

    struct BinaryInfo {// 二元运算信息
        ast::BinaryOperator op = ast::BinaryOperator::Add;
        Type left_type;
        Type right_type;
        Type operation_type;
        Type result_type;
        bool is_signed = false;
        bool has_signedness = false;
        bool is_short_circuit = false;
        EqualityKind equality_kind = EqualityKind::Scalar;
    };

    struct UnaryInfo {// 一元运算信息
        ast::UnaryOperator op = ast::UnaryOperator::Not;
        Type operand_type;
        Type operation_type;
        Type result_type;
        bool is_signed = false;
        bool result_is_place = false;
    };

    struct AssignmentInfo {// 赋值运算信息
        ast::AssignmentOperator op = ast::AssignmentOperator::Assign;
        Type place_type;
        Type value_type;
        Type operation_type;
        bool is_compound = false;
        bool is_signed = false;
        bool has_signedness = false;
    };

    // 显式类型转换的实现方式
    enum class CastKind {
        NoOp,
        Trunc,
        ZeroExtend,
        SignExtend
    };

    struct CastInfo {// 显式类型转换信息
        Type source_type;
        Type target_type;
        CastKind kind = CastKind::NoOp;
    };

    class OperationInfo {
    public:
        // 保存二元运算类型、符号性和短路规则
        void setBinary(NodeId node, const BinaryInfo& info) {
            binaries_[node] = info;
        }

        // generateBinary直接读取确定好的运算方式
        const BinaryInfo& getBinary(NodeId node) const {
            return binaries_.at(node);
        }

        bool hasBinary(NodeId node) const {
            return binaries_.find(node) != binaries_.end();
        }

        // 保存一元运算类型和结果是否为Place
        void setUnary(NodeId node, const UnaryInfo& info) {
            unaries_[node] = info;
        }

        const UnaryInfo& getUnary(NodeId node) const {
            return unaries_.at(node);
        }

        bool hasUnary(NodeId node) const {
            return unaries_.find(node) != unaries_.end();
        }

        // 保存普通赋值或复合赋值所需的运算类型
        void setAssignment(NodeId node, const AssignmentInfo& info) {
            assignments_[node] = info;
        }

        const AssignmentInfo& getAssignment(NodeId node) const {
            return assignments_.at(node);
        }

        bool hasAssignment(NodeId node) const {
            return assignments_.find(node) != assignments_.end();
        }

        // 保存检查通过的截断或扩展方式
        void setCast(NodeId node, const CastInfo& info) {
            casts_[node] = info;
        }

        const CastInfo& getCast(NodeId node) const {
            return casts_.at(node);
        }

        bool hasCast(NodeId node) const {
            return casts_.find(node) != casts_.end();
        }

    private:
        std::unordered_map<NodeId, BinaryInfo> binaries_;
        std::unordered_map<NodeId, UnaryInfo> unaries_;
        std::unordered_map<NodeId, AssignmentInfo> assignments_;
        std::unordered_map<NodeId, CastInfo> casts_;
    };


    // 5.保存字段编号、数组或Vec的索引信息、解引用后的地址类型
    // 供 emitPlace 计算地址，生成 GEP、Load 和 Store

    struct FieldAccessInfo {// 字段访问结果
        StructId struct_id = InvalidStructId;
        std::string field_name;
        std::size_t field_index = 0;
        Type base_type;
        Type field_type;
    };

    // 区分数组和Vec索引
    enum class IndexBaseKind {
        Array,
        Vec
    };

    struct IndexInfo {// 下标访问结果
        IndexBaseKind kind = IndexBaseKind::Array;
        Type container_type;
        Type element_type;
        Type index_type = Type::makeUSize();
        std::uint64_t array_length = 0;
    };

    struct DereferenceInfo {// 解引用结果
        Type source_type;
        Type target_type;
        bool result_is_place = true;
        bool mutable_place = false;
    };

    class PlaceInfo {
    public:
        // 保存已解析的字段编号，emitPlace不再按名称查找字段
        void setFieldAccess(NodeId node, const FieldAccessInfo& info) {
            field_accesses_[node] = info;
        }

        // 读取GEP需要的结构体编号和字段位置
        const FieldAccessInfo& getFieldAccess(NodeId node) const {
            return field_accesses_.at(node);
        }

        bool hasFieldAccess(NodeId node) const {
            return field_accesses_.find(node) != field_accesses_.end();
        }

        // 保存索引目标是数组还是Vec，以及元素类型
        void setIndex(NodeId node, const IndexInfo& info) {
            indices_[node] = info;
        }

        const IndexInfo& getIndex(NodeId node) const {
            return indices_.at(node);
        }

        bool hasIndex(NodeId node) const {
            return indices_.find(node) != indices_.end();
        }

        // 保存显式解引用后的类型和是否能写入
        void setDereference(NodeId node, const DereferenceInfo& info) {
            dereferences_[node] = info;
        }

        const DereferenceInfo& getDereference(NodeId node) const {
            return dereferences_.at(node);
        }

        bool hasDereference(NodeId node) const {
            return dereferences_.find(node) != dereferences_.end();
        }

    private:
        std::unordered_map<NodeId, FieldAccessInfo> field_accesses_;
        std::unordered_map<NodeId, IndexInfo> indices_;
        std::unordered_map<NodeId, DereferenceInfo> dereferences_;
    };


    // 6.保存函数、方法和内置函数的调用目标、接收者和参数信息
    // 供 generateCall、generateMethodCall 直接生成调用

    // 区分用户函数和内置函数
    enum class CallKind {
        UserFunction,
        Builtin
    };

    // 区分普通、关联和方法调用
    enum class CallForm {
        Direct,
        Associated,
        Method
    };

    // 内置函数种类
    enum class BuiltinKind {
        None,
        GetI32,
        PrintI32,
        PrintlnI32,
        BoxNew,
        VecNew,
        VecLen,
        VecIsEmpty,
        VecPush,
        VecRemove,
        ArrayLen,
        Clone
    };

    struct CallArgumentInfo {// 实参与形参的对应关系
        NodeId expression_node = ast::InvalidNodeId;
        std::size_t parameter_index = 0;
        Type parameter_type;
    };

    struct CallResolution {// 最终调用目标和参数信息
        CallKind kind = CallKind::UserFunction;
        CallForm form = CallForm::Direct;
        BuiltinKind builtin = BuiltinKind::None;
        FunctionSymbolId function_id = InvalidFunctionSymbolId;
        StructId owner_struct_id = InvalidStructId;
        std::string target_name;
        Type return_type;
        bool has_receiver = false;
        NodeId receiver_node = ast::InvalidNodeId;
        Type receiver_type;
        std::size_t receiver_argument_index = InvalidArgumentIndex;
        std::vector<CallArgumentInfo> arguments;
    };

    class CallInfo {
    public:
        // 保存最终调用目标，普通调用和方法调用使用同一张表
        void set(NodeId node, const CallResolution& info) {
            calls_[node] = info;
        }

        // 直接读取函数编号、内置操作、接收者和参数信息
        const CallResolution& get(NodeId node) const {
            return calls_.at(node);
        }

        bool has(NodeId node) const {
            return calls_.find(node) != calls_.end();
        }

    private:
        std::unordered_map<NodeId, CallResolution> calls_;
    };


    // 7.保存Block、If、Loop、Break、Continue和Return的结果类型及跳转目标
    // 供对应的generate函数生成基本块、分支和返回指令

    struct BlockInfo {// 代码块的结果类型和末尾表达式
        Type result_type;
        Type expected_type;
        bool has_expected_type = false;
        bool has_tail = false;
        NodeId tail_node = ast::InvalidNodeId;
        bool can_complete_normally = true;
    };

    struct IfInfo {// 条件分支类型
        Type condition_type;
        Type then_type;
        Type else_type;
        Type result_type;
        bool has_else = false;
        bool then_can_complete = true;
        bool else_can_complete = true;
        bool condition_can_complete = true;
    };

    // 区分while和loop
    enum class LoopKind {
        While,
        Loop
    };

    struct LoopInfo {// 循环结果和跳转记录
        LoopId id = InvalidLoopId;
        NodeId node = ast::InvalidNodeId;
        LoopKind kind = LoopKind::Loop;
        Type result_type;
        bool can_complete_normally = false;
        std::vector<NodeId> break_nodes;
        std::vector<NodeId> continue_nodes;
    };

    struct BreakInfo {// break所属循环和返回值
        LoopId target_loop = InvalidLoopId;
        bool has_value = false;
        Type value_type;
    };

    struct ContinueInfo {// continue所属循环
        LoopId target_loop = InvalidLoopId;
    };

    struct ReturnInfo {// return所属函数和返回值
        FunctionSymbolId target_function = InvalidFunctionSymbolId;
        Type expected_type;
        bool has_value = false;
        Type value_type;
    };

    class ControlFlowInfo {
    public:
        // 保存块结果、tail位置及是否能正常执行到末尾
        void setBlock(NodeId node, const BlockInfo& info) {
            blocks_[node] = info;
        }

        const BlockInfo& getBlock(NodeId node) const {
            return blocks_.at(node);
        }

        bool hasBlock(NodeId node) const {
            return blocks_.find(node) != blocks_.end();
        }

        // 保存两个分支的类型和能否到达合并位置
        void setIf(NodeId node, const IfInfo& info) {
            ifs_[node] = info;
        }

        const IfInfo& getIf(NodeId node) const {
            return ifs_.at(node);
        }

        bool hasIf(NodeId node) const {
            return ifs_.find(node) != ifs_.end();
        }

        // 同时保存循环信息和节点到LoopId的映射，循环编号不同于IR基本块编号
        void setLoop(const LoopInfo& info) {
            loops_[info.id] = info;
            loop_nodes_[info.node] = info.id;
        }

        LoopId getLoopId(NodeId node) const {
            return loop_nodes_.at(node);
        }

        const LoopInfo& getLoop(LoopId id) const {
            return loops_.at(id);
        }

        // 先由AST节点取得LoopId，再读取循环结果
        const LoopInfo& getLoopByNode(NodeId node) const {
            return getLoop(getLoopId(node));
        }

        bool hasLoop(NodeId node) const {
            return loop_nodes_.find(node) != loop_nodes_.end();
        }

        // 保存break的目标LoopId和返回值类型
        void setBreak(NodeId node, const BreakInfo& info) {
            breaks_[node] = info;
        }

        const BreakInfo& getBreak(NodeId node) const {
            return breaks_.at(node);
        }

        bool hasBreak(NodeId node) const {
            return breaks_.find(node) != breaks_.end();
        }

        // 保存continue跳转到的循环编号
        void setContinue(NodeId node, const ContinueInfo& info) {
            continues_[node] = info;
        }

        const ContinueInfo& getContinue(NodeId node) const {
            return continues_.at(node);
        }

        bool hasContinue(NodeId node) const {
            return continues_.find(node) != continues_.end();
        }

        // 保存return所属函数以及预期返回类型
        void setReturn(NodeId node, const ReturnInfo& info) {
            returns_[node] = info;
        }

        const ReturnInfo& getReturn(NodeId node) const {
            return returns_.at(node);
        }

        bool hasReturn(NodeId node) const {
            return returns_.find(node) != returns_.end();
        }

    private:
        std::unordered_map<NodeId, BlockInfo> blocks_;
        std::unordered_map<NodeId, IfInfo> ifs_;
        std::unordered_map<NodeId, LoopId> loop_nodes_;
        std::unordered_map<LoopId, LoopInfo> loops_;
        std::unordered_map<NodeId, BreakInfo> breaks_;
        std::unordered_map<NodeId, ContinueInfo> continues_;
        std::unordered_map<NodeId, ReturnInfo> returns_;
    };


    // 8.保存数组长度、元素类型、结构体初始化字段顺序和derive信息
    // 供 generateArrayList、generateArrayRepeat、generateStructInit 和 emitClone 使用

    struct ArrayInfo {// 数组长度和元素信息
        Type element_type;
        std::uint64_t length = 0;
        bool is_repeat = false;
        bool element_requires_copy = false;
    };

    struct StructInitFieldInfo {// 初始化字段信息
        NodeId initializer_node = ast::InvalidNodeId;
        NodeId value_node = ast::InvalidNodeId;
        std::string name;
        std::size_t field_index = 0;
        Type field_type;
    };

    struct StructInitInfo {// 结构体初始化信息
        StructId struct_id = InvalidStructId;
        std::vector<StructInitFieldInfo> fields;
    };

    struct TraitInfo {// 结构体支持的derive
        bool has_copy = false;
        bool has_clone = false;
        bool has_partial_eq = false;
        bool has_eq = false;
    };

    class AggregateInfo {
    public:
        // 保存数组长度、元素类型和重复初始化的Copy要求
        void setArray(NodeId node, const ArrayInfo& info) {
            arrays_[node] = info;
        }

        const ArrayInfo& getArray(NodeId node) const {
            return arrays_.at(node);
        }

        bool hasArray(NodeId node) const {
            return arrays_.find(node) != arrays_.end();
        }

        // 按初始化顺序保存字段，同时记录声明时的field_index
        void setStructInit(NodeId node, const StructInitInfo& info) {
            struct_initializers_[node] = info;
        }

        const StructInitInfo& getStructInit(NodeId node) const {
            return struct_initializers_.at(node);
        }

        bool hasStructInit(NodeId node) const {
            return struct_initializers_.find(node) != struct_initializers_.end();
        }

        // 保存derive检查结果，IR不再重复判断Copy和Clone是否合法
        void setTraits(StructId id, const TraitInfo& info) {
            traits_[id] = info;
        }

        // 读取结构体具备的Copy、Clone和比较能力
        const TraitInfo& getTraits(StructId id) const {
            return traits_.at(id);
        }

        bool hasTraits(StructId id) const {
            return traits_.find(id) != traits_.end();
        }

    private:
        std::unordered_map<NodeId, ArrayInfo> arrays_;
        std::unordered_map<NodeId, StructInitInfo> struct_initializers_;
        std::unordered_map<StructId, TraitInfo> traits_;
    };


    // 9.统一保存前面八类语义信息，Checker写入，Generator读取
    class SemanticInfo {
    public:
        SymbolInfo symbols;
        ExpressionInfo expressions;
        AdjustmentInfo adjustments;
        OperationInfo operations;
        PlaceInfo places;
        CallInfo calls;
        ControlFlowInfo control_flow;
        AggregateInfo aggregates;
    };

}
