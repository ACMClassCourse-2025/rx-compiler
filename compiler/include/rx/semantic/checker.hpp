#pragma once

#include "rx/ast/program.hpp"
#include "rx/ast/statement.hpp"
#include "rx/ast/expression.hpp"
#include "rx/semantic/declaration.hpp"
#include "rx/semantic/type.hpp"
#include "rx/semantic/scope.hpp"
#include "rx/semantic/info.hpp"

#include <memory>
#include <string>
#include <vector>

namespace rx::semantic {

    struct ExprResult {
        Type type;

        bool is_assignable = false;//能否作左值
        bool is_mutable = false;//能否mut，只有写有mut才能赋值，因为引用可以有很多副本，但赋值相当于操作变量所有权，只有一个
        bool mutable_access_blocked = false;// 判断是否因为只读而失去赋值能力
    };

    //记录循环信息的量
    struct LoopContext {
        LoopId id = InvalidLoopId; // 当前循环的语义编号
        std::vector<NodeId> break_nodes;
        std::vector<NodeId> continue_nodes;
        // 与break_types逐项对应，忽略发散的break值
        std::vector<NodeId> break_nodes_with_type;
        std::vector<NodeId> break_value_nodes;
        bool allow_value_break = false;//是否允许break带有值
        const Type* expected_type = nullptr;// return使用，预期返回值
        std::vector<Type> break_types;
    };

    struct CheckContext {// 当前函数返回类型
        
        Type return_type = Type::makeUnit();

        std::string self_type;
        std::vector<LoopContext> loops;// 判断当前进入了哪些循环的记录栈，用来给break，return等判断当前循环
        std::size_t loop_jump_floor = 0;
        FunctionSymbolId function_id = InvalidFunctionSymbolId;
    };

    

    class Checker {
    public:
        // 整个函数体检查阶段的入口
        bool checkProgram(
            const std::shared_ptr<ast::Program>& program
        );
        const SemanticInfo& getInfo() const;

    private:

        SemanticInfo info_;
        BindingId next_binding_id_ = 0;
        FunctionSymbolId next_function_id_ = 0;
        StructId next_struct_id_ = 0;
        ConstantId next_constant_id_ = 0;
        LoopId next_loop_id_ = 0;

        void saveFunctionInfo(
            const std::shared_ptr<ast::FunctionItem>& function,
            const std::string& self_type
        );
        void saveConstantInfo(
            const std::shared_ptr<ast::ConstantItem>& constant,
            const std::string& self_type,
            ConstEvaluator& evaluator
        );
        void saveAdjustment(
            NodeId owner,
            NodeId expression,
            AdjustmentRole role,
            std::size_t index,
            const Type& source,
            const Type& target
        );
        void saveDereferenceAdjustment(
            NodeId owner,
            NodeId expression,
            AdjustmentRole role,
            const Type& source,
            const Type& target
        );
        void saveMethodReceiverAdjustment(
            NodeId owner,
            NodeId expression,
            const Type& source,
            const Type& target
        );

        bool checkFunction(
            const std::shared_ptr<ast::FunctionItem>& function,
            const std::string& self_type
        );

        ExprResult checkBlock(
            const std::shared_ptr<ast::Block>& block,
            Scope& parent,
            CheckContext& context,
            const Type* expected_type = nullptr
        );

        // 原有Block检查逻辑由包装函数调用，统一保存BlockInfo
        ExprResult checkBlockImpl(
            const std::shared_ptr<ast::Block>& block,
            Scope& parent,
            CheckContext& context,
            const Type* expected_type
        );

        ExprResult checkStatement(
            const std::shared_ptr<ast::Statement>& statement,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkExpr(
            const std::shared_ptr<ast::Expr>& expr,
            Scope& scope,
            CheckContext& context,
            const Type* expected_type =nullptr
        );

        ExprResult checkExprImpl(
            const std::shared_ptr<ast::Expr>& expr,
            Scope& scope,
            CheckContext& context,
            const Type* expected_type = nullptr
        );
        
        // 具体的Expr
        ExprResult checkUnary(
            const std::shared_ptr<ast::UnaryExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkBinary(
            const std::shared_ptr<ast::BinaryExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkAssignment(
            const std::shared_ptr<ast::AssignmentExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkCast(
            const std::shared_ptr<ast::CastExpr>& expr,
            Scope& scope,
            CheckContext& context
        );
        //辅助函数
        // 获取整数或bool的实际类型，允许一层共享引用 &T
        bool getScalarOperandType(
            const Type& type,
            Type& result
        ) const;

        // 去掉外壳，保留最内层类型，允许共享引用 &T
        bool getIntegerOperandType(
            const Type& type,
            Type& result
        ) const;

        // 判断类型本身或引用指向的最终类型是否为整数或bool
        bool isOrderedType(const Type& type) const;

        // 判断左右两种类型能否进行大小比较
        bool canCompareOrder(
            const Type& left,
            const Type& right
        ) const;

        // 判断类型是否支持 PartialEq
        bool hasPartialEq(const Type& type) const;

        // 判断能否通过内置解引用到达目标类型
        bool canReachByDereference(
            const Type& from,
            const Type& target,
            bool require_mutable
        ) const;

        // 判断右侧类型能否赋给左侧类型
        bool canAssignment(
            const Type& source,
            const Type& target
        ) const;
        
        // 函数调用

        // 检查函数的普通参数
        bool checkArguments(
            const std::vector<std::shared_ptr<ast::Expr>>& arguments,
            const std::vector<std::shared_ptr<ast::FunctionParameter>>& parameters,
            std::size_t start,//从哪个位置开始检查
            const std::string& self_type,
            Scope& scope,
            CheckContext& context,//函数调用上下文
            bool& fasan,
            NodeId call_node
        );

        // 检查已经确定的函数调用
        ExprResult checkFunctionCall(
            const std::shared_ptr<ast::FunctionItem>& function,
            const std::vector<std::shared_ptr<ast::Expr>>& arguments,
            std::size_t start,
            const std::string& self_type,
            Scope& scope,
            CheckContext& context,
            bool fasan = false,
            NodeId call_node = ast::InvalidNodeId
        );

        ExprResult checkCall(
            const std::shared_ptr<ast::CallExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkCallImpl(
            const std::shared_ptr<ast::CallExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkMethodCall(
            const std::shared_ptr<ast::MethodCallExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkMethodCallImpl(
            const std::shared_ptr<ast::MethodCallExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        // 数组和结构体

        // 自动解引用一层Reference或Box，并更新修改权限
        bool dereferenceForAccess(
            Type& type,
            bool& mutable_access,
            bool& mutable_access_blocked
        ) const;

        // 判断类型是否实现Copy
        bool hasCopy(const Type& type) const;

        // 判断类型是否实现Clone
        bool hasClone(const Type& type) const;

        bool hasClone(
            const Type& type,
            std::vector<std::string>& visiting
        ) const;

        ExprResult checkFieldAccess(
            const std::shared_ptr<ast::FieldAccessExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkIndex(
            const std::shared_ptr<ast::IndexExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkArrayList(
            const std::shared_ptr<ast::ArrayListExpr>& expr,
            Scope& scope,
            CheckContext& context,
            const Type* expected_type = nullptr
        );

        ExprResult checkArrayRepeat(
            const std::shared_ptr<ast::ArrayRepeatExpr>& expr,
            Scope& scope,
            CheckContext& context,
            const Type* expected_type = nullptr
        );

        ExprResult checkStructInit(
            const std::shared_ptr<ast::StructInitExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        bool checkStructDerives(const std::shared_ptr<ast::StructItem>& structure);

        // 条件和循环
        ExprResult checkIf(
            const std::shared_ptr<ast::IfExpr>& expr,
            Scope& scope,
            CheckContext& context,
            const Type* expected_type = nullptr
        );

        // 原有If检查逻辑由包装函数调用，保存IfInfo
        ExprResult checkIfImpl(
            const std::shared_ptr<ast::IfExpr>& expr,
            Scope& scope,
            CheckContext& context,
            const Type* expected_type
        );

        ExprResult checkWhile(
            const std::shared_ptr<ast::WhileExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkLoop(
            const std::shared_ptr<ast::LoopExpr>& expr,
            Scope& scope,
            CheckContext& context,
            const Type* expected_type = nullptr
        );

        ExprResult checkReturn(
            const std::shared_ptr<ast::ReturnExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkBreak(
            const std::shared_ptr<ast::BreakExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkContinue(
            const std::shared_ptr<ast::ContinueExpr>& expr,
            Scope& scope,
            CheckContext& context
        );

        ExprResult checkPath(
            const std::shared_ptr<ast::PathExpr>& expr,
            Scope& scope,
            CheckContext& context
        );
    };

} // namespace rx::semantic
