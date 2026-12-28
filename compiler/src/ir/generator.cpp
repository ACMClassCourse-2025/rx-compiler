#include "rx/ir/generator.hpp"
#include "rx/ir/runtime.hpp"
#include <stdexcept>

namespace rx::ir{

    IRGenerator::IRGenerator(const semantic::SemanticInfo& info)
        : info_(info) {}


    IRModule IRGenerator::generateProgram(
        const ast::Program& program
    ) { //同样的，第一遍收集声明，第二遍generate

        collectDeclarations(program);

        generateFunctions(program);

        return module_;
    }

    void IRGenerator::generateFunctions(
        const ast::Program& program
    ) {
        for (const auto& item : program.items) {

            auto function = std::dynamic_pointer_cast<ast::FunctionItem>(item);

            if (function) {
                generateFunction(
                    *function,
                    functions_.at(function->node_id)
                );
                continue;
            }

            auto implementation = std::dynamic_pointer_cast<ast::ImplItem>(item);
            if (!implementation) continue;

            for (const auto& associated_item : implementation->items) {
                auto method = std::get_if<std::shared_ptr<ast::FunctionItem>>(
                    &associated_item->value
                );

                if (!method || !*method) continue;

                generateFunction(
                    **method,
                    functions_.at((*method)->node_id)
                );
            }
        }
    }

    void IRGenerator::generateFunction(
        const ast::FunctionItem& function,
        FunctionId id
    ) {
        IRFunction& ir_function = module_.functions.at(id);

        // 获取 Semantic 保存的函数信息
        const semantic::FunctionInfo& info = info_.symbols.getFunctionByNode(function.node_id);

        FunctionContext context(
            module_,
            id,
            ir_function.return_type
        );

        // 创建入口基本块
        BlockId entry = context.builder.createBlock("entry");
        context.builder.setInsertPoint(entry);

        // 为函数参数分配存储空间
        for (std::size_t i = 0; i < ir_function.parameters.size(); ++i) {

            IRValue parameter = ir_function.parameters[i];
            semantic::BindingId binding_id = info.parameter_bindings[i];

            // 为参数申请内存
            IRValue address = context.builder.createAlloca(
                parameter.type
            );

            IRPlace place;
            place.address = address;
            place.type = parameter.type;

            // 保存参数的 BindingId 对应地址
            context.locals[binding_id] = place;

            // 将参数值写入对应空间
            emitWrite(place, parameter, context);
        }

        // 生成函数体
        IRResult body = generateBlock(
            *function.body,
            context
        );

        // 函数体已经return
        if (!body.falls_through) {
            return;
        }

        // 处理函数末尾的隐式返回
        if (context.return_type.kind == IRTypeKind::Void) {
            context.builder.createRet();
        }
        else {
            context.builder.createRet(body.value);
        }
    }

    // 生成一条语句，包括变量声明
    IRResult IRGenerator::generateStatement(
        const ast::Statement& statement,
        FunctionContext& context
    ) {
        
        if (statement.category == ast::NodeKind::EmptyStatement) {
            return IRResult();
        }

        // let语句
        if (statement.category == ast::NodeKind::LetStatement) {
            return generateLet(
                static_cast<const ast::LetStatement&>(statement), context
            );
        }

        // 表达式语句生成表达式
        const ast::ExpressionStatement& expression = static_cast<const ast::ExpressionStatement&>(statement);
        IRResult result = generateExpr(*expression.expression, context);

        if (!result.falls_through) {
            return result;
        }
        return IRResult();
    }

    IRResult IRGenerator::generateBlock(
        const ast::Block& block,
        FunctionContext& context
    ) {
        // 按顺序生成普通语句
        for (const auto& statement : block.statements) {

            IRResult result = generateStatement(
                *statement,
                context
            );

            // 执行后表达式结束，不继续进行
            if (!result.falls_through) {
                return result;
            }
        }

        // 生成块末尾表达式
        if (block.tail) {
            return emitOperand(
                *block.tail, block.node_id,
                semantic::AdjustmentRole::BlockTail, 0, context
            );
        }

        return IRResult();
    }


    IRResult IRGenerator::generateExpr(
        const ast::Expr& expr,
        FunctionContext& context
    ) {
        switch (expr.category) {

            case ast::NodeKind::IntegerExpr:
                return generateInteger(
                    static_cast<const ast::IntegerExpr&>(expr),
                    context
                );

            case ast::NodeKind::BooleanExpr:
                return generateBoolean(
                    static_cast<const ast::BooleanExpr&>(expr),
                    context
                );

            case ast::NodeKind::UnitExpr:
                return IRResult();

            case ast::NodeKind::PathExpr:
                return generatePath(
                    static_cast<const ast::PathExpr&>(expr),
                    context
                );

            case ast::NodeKind::UnaryExpr:
                return generateUnary(
                    static_cast<const ast::UnaryExpr&>(expr),
                    context
                );

            case ast::NodeKind::BinaryExpr:
                return generateBinary(
                    static_cast<const ast::BinaryExpr&>(expr),
                    context
                );

            case ast::NodeKind::CastExpr:
                return generateCast(
                    static_cast<const ast::CastExpr&>(expr),
                    context
                );

            case ast::NodeKind::BlockExpr: {

                const ast::BlockExpr& block = static_cast<const ast::BlockExpr&>(expr);

                return generateBlock(
                    *block.block,
                    context
                );
            }

            case ast::NodeKind::FieldAccessExpr:
            case ast::NodeKind::IndexExpr: {

                PlaceResult place = emitPlace(
                    expr,
                    context
                );

                if (!place.falls_through) {
                    IRResult result;
                    result.falls_through = false;
                    return result;
                }

                return emitRead(
                    place.place,
                    context
                );
            }

            case ast::NodeKind::AssignmentExpr:
                return generateAssignment(
                    static_cast<const ast::AssignmentExpr&>(expr), context
                );

            case ast::NodeKind::ReturnExpr:
                return generateReturn(
                    static_cast<const ast::ReturnExpr&>(expr), context
                );

                case ast::NodeKind::IfExpr:
                return generateIf(
                    static_cast<const ast::IfExpr&>(expr), context
                );

            case ast::NodeKind::WhileExpr:
                return generateWhile(
                    static_cast<const ast::WhileExpr&>(expr), context
                );

            case ast::NodeKind::LoopExpr:
                return generateLoop(
                    static_cast<const ast::LoopExpr&>(expr), context
                );

            case ast::NodeKind::BreakExpr:
                return generateBreak(
                    static_cast<const ast::BreakExpr&>(expr), context
                );

            case ast::NodeKind::ContinueExpr:
                return generateContinue(
                    static_cast<const ast::ContinueExpr&>(expr), context
                );

            case ast::NodeKind::CallExpr:
                return generateCall(
                    static_cast<const ast::CallExpr&>(expr), context
                );

            case ast::NodeKind::MethodCallExpr:
                return generateMethodCall(
                    static_cast<const ast::MethodCallExpr&>(expr), context
                );

            case ast::NodeKind::ArrayListExpr:
                return generateArrayList(
                    static_cast<const ast::ArrayListExpr&>(expr), context
                );

            case ast::NodeKind::ArrayRepeatExpr:
                return generateArrayRepeat(
                    static_cast<const ast::ArrayRepeatExpr&>(expr), context
                );

            case ast::NodeKind::StructInitExpr:
                return generateStructInit(
                    static_cast<const ast::StructInitExpr&>(expr), context
                );

            default:
                throw std::runtime_error("generateExpr");
        }
    }


    IRValue IRGenerator::integerConstant(std::int64_t number, unsigned bits) {
        IRValue value;
        value.kind = IRValueKind::IntegerConstant;
        value.type.kind = IRTypeKind::Integer;
        value.type.bits = bits;
        value.integer = number;
        return value;
    }

    IRValue IRGenerator::emitAdjustments(
        IRValue value,
        const semantic::AdjustmentPlan* plan,
        FunctionContext& context
    ) {
        if (!plan) return value;

        //info已经顺序排列,依次操作
        for (const auto& step : plan->steps) {
            if (step.kind == semantic::AdjustmentKind::Deref) {
                value = context.builder.createLoad(lowerType(step.target_type), value);
            }
        }
        return value;
    }

    IRResult IRGenerator::emitOperand(
        const ast::Expr& expr,
        ast::NodeId owner,
        semantic::AdjustmentRole role,
        std::size_t index,
        FunctionContext& context
    ) {

        const semantic::AdjustmentPlan* plan = info_.adjustments.findPlan(owner, role, index);

        // 自动借用需要地址，不能先读出局部变量再借用它的副本
        if (plan && !plan->steps.empty()) {
            semantic::AdjustmentKind last = plan->steps.back().kind;

            if (last == semantic::AdjustmentKind::BorrowShared ||
                last == semantic::AdjustmentKind::BorrowMutable) {

                IRResult result;
                if (plan->steps.size() == 1 &&
                    info_.expressions.get(expr.node_id).value_kind == semantic::ExprValueKind::Place) { // 仅有平凡的自动借用

                    PlaceResult place = emitPlace(expr, context);
                    result.falls_through = place.falls_through;
                    result.has_value = place.has_place;
                    result.value = place.place.address;
                    return result;
                }

                IRResult value = generateExpr(expr, context);
                if (!value.falls_through) return value;

                // 先自动解引用，再借用
                if (plan->steps.size() > 1) {
                    for (std::size_t i = 0; i + 2 < plan->steps.size(); ++i) {
                        value.value = context.builder.createLoad(
                            lowerType(plan->steps[i].target_type), value.value
                        );
                    }
                    return value;
                }

                IRValue address = context.builder.createAlloca(
                    lowerType(plan->steps.back().source_type)
                );
                context.builder.createStore(value.value, address);
                value.value = address;
                return value;
            }
        }

        IRResult result = generateExpr(expr, context);
        if (!result.falls_through || !result.has_value) return result;
        result.value = emitAdjustments(result.value, plan, context);
        return result;
    }

    PlaceResult IRGenerator::emitBasePlace(
        const ast::Expr& expr,
        ast::NodeId owner,
        semantic::AdjustmentRole role,
        FunctionContext& context
    ) {
        const semantic::AdjustmentPlan* plan = info_.adjustments.findPlan(owner, role);

        // 已经是一个 Place 时直接沿用原来的地址
        if (!plan || plan->steps.empty()) {
            if (info_.expressions.get(expr.node_id).value_kind == semantic::ExprValueKind::Place) {
                return emitPlace(expr, context);
            }

            // SSA先放入内存，后续用GEP读取
            IRResult value = generateExpr(expr, context);
            PlaceResult result;
            result.falls_through = value.falls_through;

            if (!value.falls_through) {
                return result;
            }

            result.place.type = value.value.type;
            result.place.address = context.builder.createAlloca(value.value.type);
            context.builder.createStore(value.value, result.place.address);
            result.has_place = true;
            return result;
        }

        // 引用或 Box 解引用，通过最后一次解引用得到地址
        IRResult value = generateExpr(expr, context);
        PlaceResult result;
        result.falls_through = value.falls_through;

        if (!value.falls_through) {
            return result;
        }

        for (std::size_t i = 0; i + 1 < plan->steps.size(); ++i) {
            value.value = context.builder.createLoad(
                lowerType(plan->steps[i].target_type), value.value
            );
        }

        result.place.address = value.value;
        result.place.type = lowerType(plan->target_type);
        result.has_place = true;
        return result;
    }

    IRType IRGenerator::lowerType(
        const semantic::Type& type
    ) {//判断位数
        IRType result;

        switch (type.kind) {

            case semantic::TypeKind::I32:
            case semantic::TypeKind::U32:
            case semantic::TypeKind::ISize:
            case semantic::TypeKind::USize:
                result.kind = IRTypeKind::Integer;
                result.bits = 32;
                break;

            case semantic::TypeKind::Bool:
                result.kind = IRTypeKind::Integer;
                result.bits = 1;
                break;

            case semantic::TypeKind::Unit:
            case semantic::TypeKind::Never:
                result.kind = IRTypeKind::Void;
                break;

            case semantic::TypeKind::Struct:
                result.kind = IRTypeKind::NamedStruct;
                result.name = type.struct_name;
                break;

            case semantic::TypeKind::Reference:
            case semantic::TypeKind::Box:
            case semantic::TypeKind::Vec:
                result.kind = IRTypeKind::Pointer;
                break;

            case semantic::TypeKind::Array:
                result.kind = IRTypeKind::Array;
                result.element = std::make_shared<IRType>(
                    lowerType(*type.inner)
                );
                result.length = type.array_length;
                break;

            default:
                throw std::runtime_error("lowerType");
        }

        return result;
    }


    std::size_t IRGenerator::alignOf(const semantic::Type& type) {
        switch (type.kind) {
            case semantic::TypeKind::I32:
            case semantic::TypeKind::U32:
            case semantic::TypeKind::ISize:
            case semantic::TypeKind::USize:
            case semantic::TypeKind::Reference:
            case semantic::TypeKind::Box:
            case semantic::TypeKind::Vec:
                return 4;

            case semantic::TypeKind::Bool:
            case semantic::TypeKind::Unit:
            case semantic::TypeKind::Never:
                return 1;

            case semantic::TypeKind::Array:
                return alignOf(*type.inner);

            case semantic::TypeKind::Struct: {
                const semantic::StructInfo& info =
                    info_.symbols.getStruct(
                        info_.symbols.getStructIdByName(type.struct_name)
                    );

                std::size_t alignment = 1;

                // 结构体对齐看最大字段
                for (const auto& field : info.fields) {
                    std::size_t field_align = alignOf(field.type);

                    if (field_align > alignment) {
                        alignment = field_align;
                    }
                }

                return alignment;
            }

            default:
                throw std::runtime_error("alignOf: invalid type");
        }
    }


    std::size_t IRGenerator::sizeOf(const semantic::Type& type) {
        switch (type.kind) {
            case semantic::TypeKind::I32:
            case semantic::TypeKind::U32:
            case semantic::TypeKind::ISize:
            case semantic::TypeKind::USize:
            case semantic::TypeKind::Reference:
            case semantic::TypeKind::Box:
            case semantic::TypeKind::Vec:
                return 4;

            case semantic::TypeKind::Bool:
                return 1;

            case semantic::TypeKind::Unit:
            case semantic::TypeKind::Never:
                return 0;

            case semantic::TypeKind::Array:
                return sizeOf(*type.inner) * type.array_length;

            case semantic::TypeKind::Struct: {
                const semantic::StructInfo& info =
                    info_.symbols.getStruct(
                        info_.symbols.getStructIdByName(type.struct_name)
                    );

                std::size_t offset = 0;

                // 每个字段都必须从符合自身对齐的地址开始
                for (const auto& field : info.fields) {
                    std::size_t field_align = alignOf(field.type);

                    offset = IRHelper::alignTo(offset, field_align);

                    offset += sizeOf(field.type);
                }

                // 总体还需与最大字段长对齐
                return IRHelper::alignTo(offset, alignOf(type));
            }

            default:
                throw std::runtime_error("sizeOf: invalid type");
        }
    }

    
    void IRGenerator::collectDeclarations(
        const ast::Program& program
    ) {
        functions_.clear();
        clone_helpers_.clear();
        module_.type_defs.clear();
        module_.functions.clear();
        module_.globals.clear();

        // 收集结构体
        for (const auto& item : program.items) {
            auto structure = std::dynamic_pointer_cast<ast::StructItem>(item);

            if (!structure) continue;

            const auto& info = info_.symbols.getStructByNode(structure->node_id);

            IRTypeDef type_def;
            type_def.name = info.name;

            for (const auto& field : info.fields) {
                type_def.fields.push_back(lowerType(field.type));
            }

            module_.type_defs.push_back(type_def);
        }

        // 收集函数和方法
        for (const auto& item : program.items) {
            auto function = std::dynamic_pointer_cast<ast::FunctionItem>(item);

            if (function) {
                collectFunction(*function);
                continue;
            }

            auto implementation = std::dynamic_pointer_cast<ast::ImplItem>(item);

            if (!implementation) continue;

            for (const auto& associated_item : implementation->items) {
                auto method = std::get_if<std::shared_ptr<ast::FunctionItem>>(&associated_item->value);

                if (method && *method) {
                    collectFunction(**method);
                }
            }
        }

        IRType i32 = IRHelper::integerType(32);
        IRType ptr = IRHelper::pointerType();

        // 外部 I/O
        IRHelper::declareRuntimeFunction(module_, "get_i32", i32, {});
        IRHelper::declareRuntimeFunction(module_, "print_i32", IRHelper::voidType(), {i32});
        IRHelper::declareRuntimeFunction(module_, "println_i32", IRHelper::voidType(), {i32});

        // 内存分配
        IRHelper::declareRuntimeFunction(
            module_, "__rx_alloc", ptr, {i32, i32}
        );

        // 内存搬移
        IRHelper::declareRuntimeFunction(
            module_, "memcpy", ptr, {ptr, ptr, i32}
        );

        IRHelper::declareRuntimeFunction(
            module_, "memmove", ptr, {ptr, ptr, i32}
        );

        // 通用 Vec Runtime
        IRHelper::declareRuntimeFunction(
            module_, "__rx_vec_new", ptr, {i32, i32}
        );
        IRHelper::declareRuntimeFunction(
            module_, "__rx_vec_push", IRHelper::voidType(),
            {ptr, ptr, i32, i32}
        );
        IRHelper::declareRuntimeFunction(
            module_, "__rx_vec_remove", IRHelper::voidType(),
            {ptr, i32, ptr, i32}
        );
    }


    void IRGenerator::collectFunction(
        const ast::FunctionItem& function
    ) {
        const semantic::FunctionInfo& info = info_.symbols.getFunctionByNode(function.node_id);

        IRFunction ir_function;

        // 普通函数保留原名，impl使用内部名称
        if (info.owner_struct_id == semantic::InvalidStructId) {
            ir_function.name = info.name;
        }
        else {
            ir_function.name = "$rx$method$" + std::to_string(info.id);
        }

        ir_function.return_type = lowerType(info.return_type);

        for (std::size_t i = 0; i < info.parameter_types.size(); ++i) {
            IRValue parameter;
            parameter.kind = IRValueKind::Parameter;
            parameter.type = lowerType(info.parameter_types[i]);
            parameter.id = i;

            ir_function.parameters.push_back(parameter);
        }

        FunctionId id = module_.functions.size();
        functions_[function.node_id] = id;
        module_.functions.push_back(ir_function);
    }

    IRResult IRGenerator::generateInteger(
        const ast::IntegerExpr& expr,
        FunctionContext& context
    ) {
        // 获取已经确定的整数类型
        IRType type = lowerType(
            info_.expressions.get(expr.node_id).type
        );
        std::string spelling = expr.spelling;

        const std::string suffixes[] = {
            "usize", "isize", "i32", "u32"
        };

        for (const std::string& suffix : suffixes) {
            if (spelling.size() >= suffix.size() &&
                spelling.compare(
                    spelling.size() - suffix.size(),
                    suffix.size(),
                    suffix
                ) == 0) {

                spelling.erase(spelling.size() - suffix.size());
                break;
            }
        }

        std::string digits;

        for (char c : spelling) {
            if (c != '_') {
                digits.push_back(c);
            }
        }

        // 根据前缀判断进制
        int base = 10;

        if (digits.size() > 2 && digits[0] == '0') {
            if (digits[1] == 'x' || digits[1] == 'X') {
                base = 16;
                digits.erase(0, 2);
            }
            else if (digits[1] == 'b' || digits[1] == 'B') {
                base = 2;
                digits.erase(0, 2);
            }
            else if (digits[1] == 'o' || digits[1] == 'O') {
                base = 8;
                digits.erase(0, 2);
            }
        }

        // 解析整数数值
        unsigned long long number = std::stoull(digits, nullptr, base);

        // 构造整数常量
        IRValue value;
        value.kind = IRValueKind::IntegerConstant;
        value.type = type;
        value.integer = static_cast<std::int64_t>(number);

        // 返回表达式结果
        IRResult result;
        result.has_value = true;
        result.value = value;

        return result;
    }


    IRResult IRGenerator::generateBoolean(
        const ast::BooleanExpr& expr,
        FunctionContext& context
    ) {
        // bool 在 LLVM IR 中是 i1
        IRType type;
        type.kind = IRTypeKind::Integer;
        type.bits = 1;

        // 创建布尔常量
        IRValue value;
        value.kind = IRValueKind::IntegerConstant;
        value.type = type;
        value.integer = expr.value ? 1 : 0;

        IRResult result;
        result.has_value = true;
        result.value = value;

        return result;
    }


    IRResult IRGenerator::generatePath(
        const ast::PathExpr& expr,
        FunctionContext& context
    ) {
        // 根据 NodeId 找到 BindingId
        if (info_.symbols.hasBinding(expr.node_id)) {
            semantic::BindingId binding_id = info_.symbols.getBindingId(expr.node_id);

            // 优先读取直接保存在 SSA 表中的不可变标量。
            const semantic::BindingInfo& binding =
                info_.symbols.getBinding(binding_id);
            if (binding.type.isUnit()) return IRResult();

            auto ssa = context.ssa_locals.find(binding_id);
            if (ssa != context.ssa_locals.end()) {
                IRResult result;
                result.has_value = true;
                result.value = ssa->second;
                return result;
            }

            // 其他变量仍然从原有存储位置读取。
            const IRPlace& place = context.locals.at(binding_id);
            return emitRead(place, context);
        }

        // 常量值由 Semantic 保存，直接生成常量
        const semantic::PathResolution& path = info_.symbols.getPathResolution(expr.node_id);
        const semantic::ConstantInfo& constant = info_.symbols.getConstant(path.constant_id);
        if (constant.type.isUnit()) return IRResult();

        IRValue value;
        value.kind = IRValueKind::IntegerConstant;
        value.type = lowerType(constant.type);

        if (constant.type.isBool()) {
            value.integer = constant.value.bool_value ? 1 : 0;
        }
        else if (constant.type.isSignedInteger()) {
            value.integer = constant.value.signed_value;
        }
        else {
            value.integer = static_cast<std::int64_t>(
                constant.value.unsigned_value
            );
        }

        IRResult result;
        result.has_value = true;
        result.value = value;
        return result;
    }


    IRResult IRGenerator::generateLet(
        const ast::LetStatement& statement,
        FunctionContext& context
    ) {
        // 获取变量 BindingId
        semantic::BindingId binding_id = info_.symbols.getBindingId(statement.node_id);

        // 获取变量类型和可变性
        const semantic::BindingInfo& binding = info_.symbols.getBinding(binding_id);
        const semantic::Type& variable_type = binding.type;

        IRType type = lowerType(variable_type);

        // 生成初始化表达式
        IRResult initializer;

        if (statement.initializer) {
            initializer = emitOperand(
                *statement.initializer, statement.node_id,
                semantic::AdjustmentRole::LetInitializer, 0, context
            );

            if (!initializer.falls_through) {
                return initializer;
            }

        }

        if (type.kind == IRTypeKind::Void) return IRResult();

        // 不可变标量直接记录 SSA 值，不分配局部变量存储空间。
        bool is_scalar = variable_type.isInteger() ||
            variable_type.isBool() ||
            variable_type.isReference();

        if (statement.initializer &&
            !binding.mutable_binding &&
            is_scalar &&
            initializer.has_value) {
            context.ssa_locals[binding_id] = initializer.value;
            return IRResult();
        }

        // 可变变量、聚合类型和无初始化变量继续使用原来的存储方式。
        IRValue address = context.builder.createAlloca(type);

        IRPlace place;
        place.address = address;
        place.type = type;

        // 保存变量的存储位置
        context.locals[binding_id] = place;

        // 写入初始化值
        if (statement.initializer) {
            emitWrite(
                place,
                initializer.value,
                context
            );
        }

        // let语句自身不产生值
        return IRResult();
    }


    IRResult IRGenerator::generateUnary(
        const ast::UnaryExpr& expr,
        FunctionContext& context
    ) {
        // 显式借用和解引用只需要确定地址
        if (expr.op == ast::UnaryOperator::BorrowShared ||
            expr.op == ast::UnaryOperator::BorrowMutable) {
            if (info_.expressions.get(expr.operand->node_id).value_kind == semantic::ExprValueKind::Place) {
                PlaceResult place = emitPlace(*expr.operand, context);
                IRResult result;
                result.falls_through = place.falls_through;
                result.has_value = place.has_place;
                result.value = place.place.address;
                return result;
            }

            IRResult operand = generateExpr(*expr.operand, context);
            if (!operand.falls_through) {
                return operand;
            }

            IRValue address = context.builder.createAlloca(operand.value.type);
            context.builder.createStore(operand.value, address);
            operand.value = address;
            return operand;
        }

        if (expr.op == ast::UnaryOperator::Dereference) {
            PlaceResult place = emitPlace(expr, context);

            if (!place.falls_through) {
                IRResult result;
                result.falls_through = false;
                return result;
            }
            return emitRead(place.place, context);
        }

        IRResult operand = emitOperand(
            *expr.operand, expr.node_id,
            semantic::AdjustmentRole::UnaryOperand, 0, context
        );
        if (!operand.falls_through) return operand;

        IRValue mask;
        mask.kind = IRValueKind::IntegerConstant;
        mask.type = operand.value.type;

        if (expr.op == ast::UnaryOperator::Negate) {
            mask.integer = 0;
        }
        else if (operand.value.type.bits == 1) {
            mask.integer = 1;
        }
        else {
            mask.integer = -1;
        }

        IRResult result;
        result.has_value = true;

        result.value = context.builder.createBinary(
            expr.op == ast::UnaryOperator::Negate ? IROpcode::Sub : IROpcode::Xor,
            expr.op == ast::UnaryOperator::Negate ? mask : operand.value,
            expr.op == ast::UnaryOperator::Negate ? operand.value : mask
        );
        return result;
    }

    IRResult IRGenerator::generateCast(
        const ast::CastExpr& expr,
        FunctionContext& context
    ) {
        IRResult source = generateExpr(*expr.value, context);
        if (!source.falls_through) return source;

        const semantic::CastInfo& cast = info_.operations.getCast(expr.node_id);
        if (cast.kind == semantic::CastKind::NoOp) return source;

        IROpcode opcode = IROpcode::Trunc;
        if (cast.kind == semantic::CastKind::ZeroExtend) opcode = IROpcode::ZExt;
        if (cast.kind == semantic::CastKind::SignExtend) opcode = IROpcode::SExt;

        source.value = context.builder.createCast(
            opcode, source.value, lowerType(cast.target_type)
        );
        return source;
    }

    IRResult IRGenerator::generateBinary(
        const ast::BinaryExpr& expr,
        FunctionContext& context
    ) {
        const semantic::BinaryInfo& info = info_.operations.getBinary(expr.node_id);

        // 整数和 bool 仍然直接比较，其他类型先取两边的地址
        const semantic::Type& type = info.operation_type;
        if ((expr.op == ast::BinaryOperator::Equal || expr.op == ast::BinaryOperator::NotEqual) &&
            !type.isInteger() && !type.isBool()) {
            PlaceResult left = emitBasePlace(*expr.left, expr.node_id, semantic::AdjustmentRole::BinaryLeft, context);
            if (!left.falls_through) return IRResult{false};

            PlaceResult right = emitBasePlace(*expr.right, expr.node_id, semantic::AdjustmentRole::BinaryRight, context);
            if (!right.falls_through) return IRResult{false};

            IRValue value = emitEqual(left.place.address, right.place.address, type, context);
            if (expr.op == ast::BinaryOperator::NotEqual) {
                value = context.builder.createBinary(IROpcode::Xor, value, integerConstant(1, 1));
            }
            return IRResult{true, true, value};
        }

        // 先生成左操作数
        IRResult left = emitOperand(
            *expr.left, expr.node_id,
            semantic::AdjustmentRole::BinaryLeft, 0, context
        );

        if (!left.falls_through) {
            return left;
        }

        // 逻辑与、逻辑或需要短路求值
        if (expr.op == ast::BinaryOperator::LogicalAnd || expr.op == ast::BinaryOperator::LogicalOr) {

            // 短路时保留左边的结果，执行了右边再覆盖
            IRValue result_slot = context.builder.createAlloca(left.value.type);
            context.builder.createStore(left.value, result_slot);

            BlockId right_block = context.builder.createBlock("logic.right");
            BlockId merge_block = context.builder.createBlock("logic.end");

            if (expr.op == ast::BinaryOperator::LogicalAnd) {
                context.builder.createCondBr(
                    left.value,
                    right_block,
                    merge_block
                );
            }
            else {
                context.builder.createCondBr(
                    left.value,
                    merge_block,
                    right_block
                );
            }

            // 只在需要的时候生成右侧表达式
            context.builder.setInsertPoint(right_block);

            IRResult right = emitOperand(
                *expr.right, expr.node_id,
                semantic::AdjustmentRole::BinaryRight, 0, context
            );

            if (right.falls_through) {
                context.builder.createStore(right.value, result_slot);
                context.builder.createBr(merge_block);
            }

            context.builder.setInsertPoint(merge_block);
            IRResult result;
            result.has_value = true;
            result.value = context.builder.createLoad(left.value.type, result_slot);
            return result;
        }

        // 生成普通二元运算的右操作数
        IRResult right = emitOperand(
            *expr.right, expr.node_id,
            semantic::AdjustmentRole::BinaryRight, 0, context
        );

        if (!right.falls_through) {
            return right;
        }

        IRValue left_value = left.value;
        IRValue right_value = right.value;

        IRValue value;
        IROpcode opcode = IROpcode::Add;
        IRPredicate predicate = IRPredicate::EQ;

        bool is_comparison = false;
        bool is_signed = info.is_signed;

        switch (expr.op) {

            case ast::BinaryOperator::Add:
                opcode = IROpcode::Add;
                break;

            case ast::BinaryOperator::Subtract:
                opcode = IROpcode::Sub;
                break;

            case ast::BinaryOperator::Multiply:
                opcode = IROpcode::Mul;
                break;

            case ast::BinaryOperator::Divide:
                opcode = is_signed ?
                    IROpcode::SDiv : IROpcode::UDiv;
                break;

            case ast::BinaryOperator::Remainder:
                opcode = is_signed ?
                    IROpcode::SRem : IROpcode::URem;
                break;

            case ast::BinaryOperator::BitAnd:
                opcode = IROpcode::And;
                break;

            case ast::BinaryOperator::BitOr:
                opcode = IROpcode::Or;
                break;

            case ast::BinaryOperator::BitXor:
                opcode = IROpcode::Xor;
                break;

            case ast::BinaryOperator::ShiftLeft:
                opcode = IROpcode::Shl;
                break;

            case ast::BinaryOperator::ShiftRight:
                opcode = is_signed ?
                    IROpcode::AShr : IROpcode::LShr;
                break;

            case ast::BinaryOperator::Equal:
                is_comparison = true;
                predicate = IRPredicate::EQ;
                break;

            case ast::BinaryOperator::NotEqual:
                is_comparison = true;
                predicate = IRPredicate::NE;
                break;

            case ast::BinaryOperator::Less:
                is_comparison = true;
                predicate = is_signed ?
                    IRPredicate::SLT : IRPredicate::ULT;
                break;

            case ast::BinaryOperator::LessEqual:
                is_comparison = true;
                predicate = is_signed ?
                    IRPredicate::SLE : IRPredicate::ULE;
                break;

            case ast::BinaryOperator::Greater:
                is_comparison = true;
                predicate = is_signed ?
                    IRPredicate::SGT : IRPredicate::UGT;
                break;

            case ast::BinaryOperator::GreaterEqual:
                is_comparison = true;
                predicate = is_signed ?
                    IRPredicate::SGE : IRPredicate::UGE;
                break;

            default:
                throw std::runtime_error("generateBinary");
        }

        // 移位量只取低5位
        if (opcode == IROpcode::Shl || opcode == IROpcode::AShr || opcode == IROpcode::LShr) {
            right_value = context.builder.createBinary(IROpcode::And, right_value, integerConstant(31, 32));
        }

        if (is_comparison) {
            value = context.builder.createICmp(
                predicate,
                left_value,
                right_value
            );
        }
        else {
            value = context.builder.createBinary(
                opcode,
                left_value,
                right_value
            );
        }

        IRResult result;
        result.has_value = true;
        result.value = value;

        return result;
    }


    IRResult IRGenerator::generateReturn(
        const ast::ReturnExpr& expr,
        FunctionContext& context
    ) {
        IRResult result;
        result.falls_through = false;

        // return;
        if (!expr.value) {
            context.builder.createRet();
            return result;
        }

        // return value;
        IRResult value = emitOperand(
            *expr.value, expr.node_id,
            semantic::AdjustmentRole::ReturnValue, 0, context
        );

        // 如果返回值表达式本身已经结束
        if (!value.falls_through) {
            return value;
        }

        if (context.return_type.kind == IRTypeKind::Void) {
            context.builder.createRet();
            return result;
        }

        context.builder.createRet(value.value);

        return result;
    }


    IRResult IRGenerator::generateAssignment(
        const ast::AssignmentExpr& expr,
        FunctionContext& context
    ) {
        // 普通赋值先求右值，再求左侧存储位置，保持 Rx 规定的副作用顺序。
        if (expr.op == ast::AssignmentOperator::Assign) {
            IRResult right = emitOperand(
                *expr.value, expr.node_id,
                semantic::AdjustmentRole::AssignmentValue, 0, context
            );
            if (!right.falls_through) return right;

            PlaceResult place = emitPlace(*expr.place, context);
            if (!place.falls_through) {
                IRResult result;
                result.falls_through = false;
                return result;
            }

            emitWrite(place.place, right.value, context);
            return IRResult();
        }

        // 复合赋值保留原有求值顺序：先定位左值、读取旧值，再计算右值。
        PlaceResult place = emitPlace(*expr.place, context);
        if (!place.falls_through) {
            IRResult result;
            result.falls_through = false;
            return result;
        }

        IRResult old_value = emitRead(place.place, context);

        IRResult right = emitOperand(
            *expr.value, expr.node_id,
            semantic::AdjustmentRole::AssignmentValue, 0, context
        );
        if (!right.falls_through) return right;

        const semantic::AssignmentInfo& info = info_.operations.getAssignment(expr.node_id);

        IRValue right_value = right.value;

        // 选择运算指令
        IROpcode opcode = IROpcode::Add;
        bool is_signed = info.is_signed;

        switch (expr.op) {

            case ast::AssignmentOperator::Add:
                opcode = IROpcode::Add;
                break;

            case ast::AssignmentOperator::Subtract:
                opcode = IROpcode::Sub;
                break;

            case ast::AssignmentOperator::Multiply:
                opcode = IROpcode::Mul;
                break;

            case ast::AssignmentOperator::Divide:
                opcode = is_signed ?
                    IROpcode::SDiv : IROpcode::UDiv;
                break;

            case ast::AssignmentOperator::Remainder:
                opcode = is_signed ?
                    IROpcode::SRem : IROpcode::URem;
                break;

            case ast::AssignmentOperator::BitAnd:
                opcode = IROpcode::And;
                break;

            case ast::AssignmentOperator::BitOr:
                opcode = IROpcode::Or;
                break;

            case ast::AssignmentOperator::BitXor:
                opcode = IROpcode::Xor;
                break;

            case ast::AssignmentOperator::ShiftLeft:
                opcode = IROpcode::Shl;
                break;

            case ast::AssignmentOperator::ShiftRight:
                opcode = is_signed ?
                    IROpcode::AShr : IROpcode::LShr;
                break;

            default:
                throw std::runtime_error("generateAssignment");
        }

        // 移位量只取低5位
        if (opcode == IROpcode::Shl || opcode == IROpcode::AShr || opcode == IROpcode::LShr) {
            right_value = context.builder.createBinary(IROpcode::And, right_value, integerConstant(31, 32));
        }

        // 生成复合运算
        IRValue value = context.builder.createBinary(
            opcode,
            old_value.value,
            right_value
        );

        // 写回原来的地址
        emitWrite(
            place.place,
            value,
            context
        );

        // 赋值表达式结果是 Unit
        return IRResult();
    }



    




    PlaceResult IRGenerator::emitPlace(
        const ast::Expr& expr,
        FunctionContext& context
    ) {
        PlaceResult result;

        // 普通变量
        if (expr.category == ast::NodeKind::PathExpr) {
            semantic::BindingId binding_id = info_.symbols.getBindingId(expr.node_id);

            // SSA 变量只有在真正需要地址时才分配内存。
            if (context.locals.find(binding_id) == context.locals.end()) {
                auto ssa = context.ssa_locals.find(binding_id);
                if (ssa != context.ssa_locals.end()) {
                    IRPlace place;
                    place.type = lowerType(
                        info_.symbols.getBinding(binding_id).type
                    );
                    place.address = context.builder.createAlloca(place.type);
                    context.builder.createStore(ssa->second, place.address);
                    context.locals[binding_id] = place;
                }
            }

            result.place = context.locals.at(binding_id);
            result.has_place = true;
            return result;
        }

        // 显式解引用：操作数的值就是要访问的地址
        if (expr.category == ast::NodeKind::UnaryExpr) {
            const ast::UnaryExpr& unary = static_cast<const ast::UnaryExpr&>(expr);
            IRResult pointer = generateExpr(*unary.operand, context);
            if (!pointer.falls_through) {
                result.falls_through = false;
                return result;
            }
            result.place.address = pointer.value;
            result.place.type = lowerType(
                info_.places.getDereference(expr.node_id).target_type
            );
            result.has_place = true;
            return result;
        }

        // 结构体字段
        if (expr.category == ast::NodeKind::FieldAccessExpr) {
            const ast::FieldAccessExpr& field = static_cast<const ast::FieldAccessExpr&>(expr);
            const semantic::FieldAccessInfo& access = info_.places.getFieldAccess(expr.node_id);

            PlaceResult base = emitBasePlace(
                *field.base, expr.node_id,
                semantic::AdjustmentRole::FieldBase, context
            );
            if (!base.falls_through) return base;

            IRValue zero = integerConstant(0);
            IRValue index = integerConstant(access.field_index);
            result.place.address = context.builder.createGEP(
                lowerType(access.base_type), base.place.address, {zero, index}
            );
            result.place.type = lowerType(access.field_type);
            result.has_place = true;
            return result;
        }

        // 数组索引
        const ast::IndexExpr& expr_index = static_cast<const ast::IndexExpr&>(expr);
        const semantic::IndexInfo& index_info = info_.places.getIndex(expr.node_id);

        PlaceResult base = emitBasePlace(
            *expr_index.base, expr.node_id,
            semantic::AdjustmentRole::IndexBase, context
        );
        if (!base.falls_through) return base;

        IRResult index = emitOperand(
            *expr_index.index, expr.node_id,
            semantic::AdjustmentRole::IndexValue, 0, context
        );
        if (!index.falls_through) {
            result.falls_through = false;
            return result;
        }

        // Vec<T> 的变量槽中保存 Header 指针。
        // Header = { ptr data, i32 len, i32 cap }。
        // 先取 data，再按元素类型和下标计算元素地址。
        if (index_info.kind == semantic::IndexBaseKind::Vec) {
            IRType ptr = IRHelper::pointerType();
            IRType header = IRHelper::vecHeaderType();

            IRValue vec = context.builder.createLoad(ptr, base.place.address);
            IRValue data_slot = context.builder.createGEP(
                header, vec, {integerConstant(0), integerConstant(0)}
            );
            IRValue data = context.builder.createLoad(ptr, data_slot);

            result.place.address = context.builder.createGEP(
                lowerType(index_info.element_type), data, {index.value}
            );
            result.place.type = lowerType(index_info.element_type);
            result.has_place = true;
            return result;
        }

        result.place.address = context.builder.createGEP(
            lowerType(index_info.container_type),
            base.place.address, {integerConstant(0), index.value}
        );
        result.place.type = lowerType(index_info.element_type);
        result.has_place = true;
        return result;
    }

    IRResult IRGenerator::emitRead(
        const IRPlace& place,
        FunctionContext& context
    ) {
        IRResult result;
        result.has_value = true;
        result.value = context.builder.createLoad(place.type, place.address);
        return result;
    }

    void IRGenerator::emitWrite(
        const IRPlace& place,
        const IRValue& value,
        FunctionContext& context
    ) {
        context.builder.createStore(
            value,
            place.address
        );
    }

    IRValue IRGenerator::emitEqual(
        const IRValue& left, const IRValue& right,
        const semantic::Type& type, FunctionContext& context
    ) {
        IRBuilder& builder = context.builder;
        if (type.isInteger() || type.isBool()) {
            IRType ir_type = lowerType(type);
            IRValue a = builder.createLoad(ir_type, left);
            IRValue b = builder.createLoad(ir_type, right);
            return builder.createICmp(IRPredicate::EQ, a, b);
        }

        // 引用和 Box 都要比较指向的内容
        if (type.isReference() || type.isBox()) {
            IRValue a = builder.createLoad(IRHelper::pointerType(), left);
            IRValue b = builder.createLoad(IRHelper::pointerType(), right);
            return emitEqual(a, b, *type.inner, context);
        }

        FunctionId id = ensureEqualHelper(type);
        IRValue callee = IRHelper::runtimeFunction(module_.functions.at(id).name);
        return builder.createCall(callee, IRHelper::integerType(1), {left, right});
    }

    FunctionId IRGenerator::ensureEqualHelper(const semantic::Type& type) {
        for (const auto& entry : equal_helpers_) {
            if (entry.first == type) return entry.second;
        }

        IRType ptr = IRHelper::pointerType();
        IRType i32 = IRHelper::integerType(32);
        IRValue left, right;
        left.kind = right.kind = IRValueKind::Parameter;
        left.type = right.type = ptr;
        left.id = 0;
        right.id = 1;

        IRFunction function;
        function.name = "$rx$equal$" + std::to_string(equal_helpers_.size());
        function.return_type = IRHelper::integerType(1);
        function.parameters = {left, right};

        // 先记下函数编号，比较 Vec<Node> 的元素时还会用到 Node 的比较函数
        FunctionId id = module_.functions.size();
        module_.functions.push_back(function);
        equal_helpers_.push_back({type, id});

        FunctionContext context(module_, id, function.return_type);
        IRBuilder& builder = context.builder;
        BlockId entry = builder.createBlock("equal.entry");
        BlockId fail = builder.createBlock("equal.fail");
        builder.setInsertPoint(fail);
        builder.createRet(integerConstant(0, 1));
        builder.setInsertPoint(entry);

        IRValue zero = integerConstant(0);
        if (type.isStruct()) {
            IRType ir_type = lowerType(type);
            const auto& info = info_.symbols.getStruct(info_.symbols.getStructIdByName(type.struct_name));
            for (const auto& field : info.fields) {
                IRValue index = integerConstant(field.index);
                IRValue a = builder.createGEP(ir_type, left, {zero, index});
                IRValue b = builder.createGEP(ir_type, right, {zero, index});
                IRValue equal = emitEqual(a, b, field.type, context);
                BlockId next = builder.createBlock("equal.next");
                builder.createCondBr(equal, next, fail);
                builder.setInsertPoint(next);
            }
            builder.createRet(integerConstant(1, 1));
            return id;
        }

        // 数组长度由类型确定，Vec 先比较长度，再取出数据地址
        IRValue length = integerConstant(type.array_length);
        if (type.isVec()) {
            IRType header = IRHelper::vecHeaderType();
            IRValue a = builder.createLoad(ptr, left);
            IRValue b = builder.createLoad(ptr, right);
            IRValue one = integerConstant(1);
            length = builder.createLoad(i32, builder.createGEP(header, a, {zero, one}));
            IRValue other_length = builder.createLoad(i32, builder.createGEP(header, b, {zero, one}));
            IRValue same_length = builder.createICmp(IRPredicate::EQ, length, other_length);
            BlockId data = builder.createBlock("equal.data");
            builder.createCondBr(same_length, data, fail);
            builder.setInsertPoint(data);
            left = builder.createLoad(ptr, builder.createGEP(header, a, {zero, zero}));
            right = builder.createLoad(ptr, builder.createGEP(header, b, {zero, zero}));
        }

        IRValue index_slot = builder.createAlloca(i32);
        builder.createStore(zero, index_slot);
        BlockId cond = builder.createBlock("equal.cond");
        BlockId body = builder.createBlock("equal.body");
        BlockId end = builder.createBlock("equal.end");
        builder.createBr(cond);

        builder.setInsertPoint(cond);
        IRValue index = builder.createLoad(i32, index_slot);
        IRValue more = builder.createICmp(IRPredicate::ULT, index, length);
        builder.createCondBr(more, body, end);

        builder.setInsertPoint(body);
        IRType element = lowerType(*type.inner);
        IRValue a = builder.createGEP(element, left, {index});
        IRValue b = builder.createGEP(element, right, {index});
        IRValue equal = emitEqual(a, b, *type.inner, context);
        IRValue next = builder.createBinary(IROpcode::Add, index, integerConstant(1));
        builder.createStore(next, index_slot);
        builder.createCondBr(equal, cond, fail);

        builder.setInsertPoint(end);
        builder.createRet(integerConstant(1, 1));
        return id;
    }

    IRResult IRGenerator::emitClone(
        const IRValue& value,
        const semantic::Type& type,
        FunctionContext& context
    ) {
        IRResult result;

        IRType ir_type = lowerType(type);

        if (type.isUnit()) {
            return result;
        }

        // 基本类型和共享引用直接复制
        if (type.isInteger() || type.isBool()) {
            result.has_value = true;
            result.value = value;
            return result;
        }

        if (type.isReference()) {
            result.has_value = true;
            result.value = value;
            return result;
        }

        // 数组,逐个 Clone 元素
        if (type.isArray()) {

            IRType element_type = lowerType(*type.inner);
            // 保存源数组
            IRValue source_address = context.builder.createAlloca(ir_type);
            context.builder.createStore(
                value,
                source_address
            );

            // 创建目标数组
            IRValue target_address = context.builder.createAlloca(ir_type);

            IRValue zero;
            zero.kind = IRValueKind::IntegerConstant;
            zero.type.kind = IRTypeKind::Integer;
            zero.type.bits = 32;
            zero.integer = 0;

            // 逐个复制元素
            for (std::uint64_t i = 0; i < type.array_length; ++i) {

                IRValue index;
                index.kind = IRValueKind::IntegerConstant;
                index.type.kind = IRTypeKind::Integer;
                index.type.bits = 32;
                index.integer = static_cast<std::int64_t>(i);

                IRValue source_element = context.builder.createGEP(
                    ir_type,
                    source_address,
                    {zero, index}
                );

                IRValue element_value = context.builder.createLoad(
                    element_type,
                    source_element
                );

                IRResult cloned = emitClone(
                    element_value,
                    *type.inner,
                    context
                );

                IRValue target_element = context.builder.createGEP(
                    ir_type,
                    target_address,
                    {zero, index}
                );

                context.builder.createStore(
                    cloned.value,
                    target_element
                );
            }

            result.value = context.builder.createLoad(
                ir_type,
                target_address
            );

            result.has_value = true;
            return result;
        }

        // Struct,逐个 Clone 字段
        if (type.isStruct()) {

            const semantic::StructInfo& struct_info =
                info_.symbols.getStruct(
                    info_.symbols.getStructIdByName(type.struct_name)
                );

            IRValue source_address = context.builder.createAlloca(ir_type);

            context.builder.createStore(
                value,
                source_address
            );

            IRValue target_address = context.builder.createAlloca(ir_type);

            IRValue zero;
            zero.kind = IRValueKind::IntegerConstant;
            zero.type.kind = IRTypeKind::Integer;
            zero.type.bits = 32;
            zero.integer = 0;

            for (const auto& field : struct_info.fields) {

                IRType field_type = lowerType(field.type);

                IRValue index;
                index.kind = IRValueKind::IntegerConstant;
                index.type.kind = IRTypeKind::Integer;
                index.type.bits = 32;
                index.integer = static_cast<std::int64_t>(field.index);

                IRValue source_field = context.builder.createGEP(
                    ir_type,
                    source_address,
                    {zero, index}
                );

                IRValue field_value = context.builder.createLoad(
                    field_type,
                    source_field
                );

                IRResult cloned = emitClone(
                    field_value,
                    field.type,
                    context
                );

                IRValue target_field = context.builder.createGEP(
                    ir_type,
                    target_address,
                    {zero, index}
                );

                context.builder.createStore(
                    cloned.value,
                    target_field
                );
            }

            result.value = context.builder.createLoad(
                ir_type,
                target_address
            );

            result.has_value = true;
            return result;
        }

        // Box / Vec 生成类型专用 Clone 函数，保证堆内存独立。
        // 对递归结构体，helper 先登记后生成函数体，因此不会无限递归。
        if (type.isBox() || type.isVec()) {
            FunctionId id = ensureCloneHelper(type);
            std::string name = module_.functions.at(id).name;

            result.value = context.builder.createCall(
                IRHelper::runtimeFunction(name), ir_type, {value}
            );
            result.has_value = true;
            return result;
        }

        throw std::runtime_error("emitClone");
    }





    FunctionId IRGenerator::ensureCloneHelper(const semantic::Type& type) {
        // 先寻找已建立的 helper，递归的 Vec<Node> 会复用同一个函数。
        for (const auto& entry : clone_helpers_) {
            if (entry.first == type) return entry.second;
        }

        IRType ir_type = lowerType(type);
        IRFunction function;
        function.name = "$rx$clone$" + std::to_string(clone_helpers_.size());
        function.return_type = ir_type;

        IRValue parameter;
        parameter.kind = IRValueKind::Parameter;
        parameter.type = ir_type;
        parameter.id = 0;
        function.parameters.push_back(parameter);

        FunctionId id = module_.functions.size();
        module_.functions.push_back(function);
        clone_helpers_.push_back({type, id});

        FunctionContext context(module_, id, ir_type);
        BlockId entry = context.builder.createBlock("clone.entry");
        context.builder.setInsertPoint(entry);

        IRType ptr = IRHelper::pointerType();
        IRType i32 = IRHelper::integerType(32);

        if (type.isBox()) {
            const semantic::Type& element_type = *type.inner;
            std::size_t size = sizeOf(element_type);
            if (size == 0) size = 1;

            IRValue target = context.builder.createCall(
                IRHelper::runtimeFunction("__rx_alloc"), ptr,
                {integerConstant(size), integerConstant(alignOf(element_type))}
            );

            if (!element_type.isUnit()) {
                IRType element_ir = lowerType(element_type);
                IRValue source = context.builder.createLoad(element_ir, parameter);
                IRResult copied = emitClone(source, element_type, context);
                context.builder.createStore(copied.value, target);
            }

            context.builder.createRet(target);
            return id;
        }

        // Vec<T>：创建独立的 Header，逐个深拷贝元素并 push。
        const semantic::Type& element_type = *type.inner;
        IRType element_ir = lowerType(element_type);
        IRType header = IRHelper::vecHeaderType();

        IRValue target = context.builder.createCall(
            IRHelper::runtimeFunction("__rx_vec_new"), ptr,
            {integerConstant(sizeOf(element_type)),
             integerConstant(alignOf(element_type))}
        );

        IRValue data_field = context.builder.createGEP(
            header, parameter, {integerConstant(0), integerConstant(0)}
        );
        IRValue data = context.builder.createLoad(ptr, data_field);

        IRValue length_field = context.builder.createGEP(
            header, parameter, {integerConstant(0), integerConstant(1)}
        );
        IRValue length = context.builder.createLoad(i32, length_field);

        IRValue index_slot = context.builder.createAlloca(i32);
        context.builder.createStore(integerConstant(0), index_slot);

        BlockId condition_block = context.builder.createBlock("clone.cond");
        BlockId body_block = context.builder.createBlock("clone.body");
        BlockId exit_block = context.builder.createBlock("clone.end");

        context.builder.createBr(condition_block);
        context.builder.setInsertPoint(condition_block);
        IRValue index = context.builder.createLoad(i32, index_slot);
        IRValue condition = context.builder.createICmp(
            IRPredicate::ULT, index, length
        );
        context.builder.createCondBr(condition, body_block, exit_block);

        context.builder.setInsertPoint(body_block);
        IRValue element_slot;

        if (element_type.isUnit()) {
            // Unit 元素不携带数据，仍需按原长度进行 push。
            element_slot = context.builder.createAlloca(
                IRHelper::integerType(8)
            );
        }
        else {
            IRValue source_element = context.builder.createGEP(
                element_ir, data, {index}
            );
            IRValue source = context.builder.createLoad(
                element_ir, source_element
            );
            IRResult copied = emitClone(source, element_type, context);
            element_slot = context.builder.createAlloca(element_ir);
            context.builder.createStore(copied.value, element_slot);
        }

        context.builder.createCall(
            IRHelper::runtimeFunction("__rx_vec_push"),
            IRHelper::voidType(),
            {target, element_slot,
             integerConstant(sizeOf(element_type)),
             integerConstant(alignOf(element_type))}
        );

        IRValue next_index = context.builder.createBinary(
            IROpcode::Add, index, integerConstant(1)
        );
        context.builder.createStore(next_index, index_slot);
        context.builder.createBr(condition_block);

        context.builder.setInsertPoint(exit_block);
        context.builder.createRet(target);
        return id;
    }

    // 生成数组列表，例如 [1, 2, 3]
    IRResult IRGenerator::generateArrayList(
        const ast::ArrayListExpr& expr,
        FunctionContext& context
    ) {
        // 数组的完整类型已经在 Semantic 阶段确定
        IRType type = lowerType(info_.expressions.get(expr.node_id).type);
        IRValue address = context.builder.createAlloca(type);

        // 按源码顺序生成每个元素，并写入数组相应位置
        for (std::size_t i = 0; i < expr.elements.size(); ++i) {
            IRResult element = emitOperand(
                *expr.elements[i], expr.node_id,
                semantic::AdjustmentRole::ArrayElement, i, context
            );
            if (!element.falls_through) return element;

            IRValue index = integerConstant(static_cast<std::int64_t>(i));
            IRValue element_address = context.builder.createGEP(
                type, address, {integerConstant(0), index}
            );
            context.builder.createStore(element.value, element_address);
        }

        // 从临时存储位置取出完整数组值，作为表达式结果
        IRPlace place;
        place.address = address;
        place.type = type;
        return emitRead(place, context);
    }


    // 生成重复元素的数组
    IRResult IRGenerator::generateArrayRepeat(
        const ast::ArrayRepeatExpr& expr,
        FunctionContext& context
    ) {
        // 读取长度
        const semantic::ArrayInfo& info = info_.aggregates.getArray(expr.node_id);

        // 重复元素只求值一次，之后把它复制到各个位置
        IRResult element = emitOperand(
            *expr.element, expr.node_id,
            semantic::AdjustmentRole::ArrayRepeatElement, 0, context
        );
        if (!element.falls_through) return element;

        IRType type = lowerType(info_.expressions.get(expr.node_id).type);
        IRValue address = context.builder.createAlloca(type);

        for (std::uint64_t i = 0; i < info.length; ++i) {
            IRValue index = integerConstant(static_cast<std::int64_t>(i));
            IRValue element_address = context.builder.createGEP(
                type, address, {integerConstant(0), index}
            );
            context.builder.createStore(element.value, element_address);
        }

        // 返回构造好的数组值
        IRPlace place;
        place.address = address;
        place.type = type;
        return emitRead(place, context);
    }


    // 生成结构体初始化，例如 Point{x: 1, y: 2}
    IRResult IRGenerator::generateStructInit(
        const ast::StructInitExpr& expr,
        FunctionContext& context
    ) {
        // 读取结构体名称的储存位置
        const semantic::StructInitInfo& info = info_.aggregates.getStructInit(expr.node_id);
        IRType type = lowerType(info_.expressions.get(expr.node_id).type);
        IRValue address = context.builder.createAlloca(type);

        // 按源码顺序求字段值，按字段定义的顺序写入结构体
        for (std::size_t i = 0; i < info.fields.size(); ++i) {

            const semantic::StructInitFieldInfo& field = info.fields[i];
            IRResult value = emitOperand(
                *expr.fields[i]->value, expr.node_id,
                semantic::AdjustmentRole::StructFieldValue,
                field.field_index, context
            );
            if (!value.falls_through) return value;

            IRValue index = integerConstant(
                static_cast<std::int64_t>(field.field_index)
            );
            IRValue field_address = context.builder.createGEP(
                type, address, {integerConstant(0), index}
            );
            context.builder.createStore(value.value, field_address);
        }

        
        IRPlace place;
        place.address = address;
        place.type = type;
        return emitRead(place, context);
    }

    IRResult IRGenerator::generateIf(
        const ast::IfExpr& expr,
        FunctionContext& context
    ) {
        
        const semantic::IfInfo& info = info_.control_flow.getIf(expr.node_id);

        // if 条件本身可能发散，例如条件可能存在return
        IRResult condition = generateExpr(*expr.condition, context);
        if (!condition.falls_through) return condition;

        // 使用公共内存槽消去phi，注意到只需要对两个分支存储在同一个位置即可
        bool has_merge = info.then_can_complete || info.else_can_complete;
        IRType result_type = lowerType(info.result_type);

        bool has_value = has_merge && result_type.kind != IRTypeKind::Void;
        IRValue result_slot;//公共内存槽

        if (has_value) {
            result_slot = context.builder.createAlloca(result_type);
        }

        // 创建then、else基本块
        BlockId then_block = context.builder.createBlock("if.then");
        BlockId else_block = 0;
        if (info.has_else) {
            else_block = context.builder.createBlock("if.else");
        }

        BlockId merge_block = 0;
        if (has_merge) {
            merge_block = context.builder.createBlock("if.end");
        }

        // 没有 else 时直接进入合并块
        if (info.has_else) {
            context.builder.createCondBr(
                condition.value, then_block, else_block
            );
        }
        else {
            context.builder.createCondBr(
                condition.value, then_block, merge_block
            );
        }

        context.builder.setInsertPoint(then_block);
        IRResult then_result;
        for (const auto& statement : expr.then_block->statements) {
            then_result = generateStatement(*statement, context);
            if (!then_result.falls_through) break;
        }

        // 使用 IfThenValue 调整then 块的末尾表达式
        if (then_result.falls_through && expr.then_block->tail) {
            then_result = emitOperand(
                *expr.then_block->tail,
                expr.node_id,
                semantic::AdjustmentRole::IfThenValue,
                0,
                context
            );
        }

        // then 分支正常结束时，保存它的结果并跳往合并块
        if (then_result.falls_through && has_merge) {
            if (has_value) {
                context.builder.createStore(then_result.value, result_slot);
            }
            context.builder.createBr(merge_block);
        }

        IRResult else_result;
        if (info.has_else) {
            context.builder.setInsertPoint(else_block);

            if (expr.else_branch->category == ast::NodeKind::BlockExpr) {

                // 直接生成 else 块，末尾表达式使用 IfElseValue
                const ast::BlockExpr& block_expr = static_cast<const ast::BlockExpr&>(*expr.else_branch);

                for (const auto& statement : block_expr.block->statements) {
                    else_result = generateStatement(*statement, context);
                    if (!else_result.falls_through) break;
                }

                if (else_result.falls_through && block_expr.block->tail) {
                    else_result = emitOperand(
                        *block_expr.block->tail,
                        expr.node_id,
                        semantic::AdjustmentRole::IfElseValue,
                        0,
                        context
                    );
                }
            }
            else {
                
                else_result = emitOperand(
                    *expr.else_branch,
                    expr.node_id,
                    semantic::AdjustmentRole::IfElseValue,
                    0,
                    context
                );
            }

            // else 分支正常结束时，保存它的结果并跳转
            if (else_result.falls_through && has_merge) {
                if (has_value) {
                    context.builder.createStore(else_result.value, result_slot);
                }
                context.builder.createBr(merge_block);
            }
        }

        // 两个分支都发散时，if 表达式终止
        if (!has_merge) {
            IRResult result;
            result.falls_through = false;
            return result;
        }

        context.builder.setInsertPoint(merge_block);

        IRResult result;
        if (has_value) {
            result.has_value = true;
            result.value = context.builder.createLoad(result_type, result_slot);
        }
        return result;
    }


    
    IRResult IRGenerator::generateWhile(
        const ast::WhileExpr& expr,
        FunctionContext& context
    ) {// while 每次先判断条件，若为continue 回到条件判断，break 则跳到出口

        BlockId cond_block = context.builder.createBlock("while.cond");
        context.builder.createBr(cond_block);
        context.builder.setInsertPoint(cond_block);

        // 条件本身可能发散，此时不会执行循环体
        IRResult condition = generateExpr(*expr.condition, context);
        if (!condition.falls_through) return condition;

        // true执行循环，false离开
        BlockId body_block = context.builder.createBlock("while.body");
        BlockId exit_block = context.builder.createBlock("while.end");
        context.builder.createCondBr(condition.value, body_block, exit_block);

        // 保存当前循环的跳转位置
        LoopFrame frame;
        frame.break_target = exit_block;
        frame.continue_target = cond_block;
        context.loops.push_back(frame);

        context.builder.setInsertPoint(body_block);
        IRResult body = generateBlock(*expr.body, context);
        if (body.falls_through) {
            context.builder.createBr(cond_block);
        }
        context.loops.pop_back();

        context.builder.setInsertPoint(exit_block);
        return IRResult();
    }


    // loop 没有条件，每次执行循环体
    IRResult IRGenerator::generateLoop(
        const ast::LoopExpr& expr,
        FunctionContext& context
    ) {
        const semantic::LoopInfo& info = info_.control_flow.getLoopByNode(expr.node_id);

        // 非Unit结果需要写入同一个公共内存槽。
        IRType type = lowerType(info.result_type);
        LoopFrame frame;
        if (type.kind != IRTypeKind::Void) {
            frame.has_result_slot = true;
            frame.result_slot.type = type;
            frame.result_slot.address = context.builder.createAlloca(type);
        }

        BlockId body_block = context.builder.createBlock("loop.body");
        BlockId exit_block = context.builder.createBlock("loop.end");
        frame.continue_target = body_block;
        frame.break_target = exit_block;
        context.builder.createBr(body_block);

        // 把当前循环放入栈，生成循环体。
        context.loops.push_back(frame);
        context.builder.setInsertPoint(body_block);
        IRResult body = generateBlock(*expr.body, context);
        if (body.falls_through) {
            context.builder.createBr(body_block);
        }
        context.loops.pop_back();

        context.builder.setInsertPoint(exit_block);
        IRResult result;
        if (!info.can_complete_normally) {
            context.builder.createUnreachable();
            result.falls_through = false;
            return result;
        }

        // 非Unit从公共槽读取
        if (frame.has_result_slot) {
            result.has_value = true;
            result.value = context.builder.createLoad(type, frame.result_slot.address);
        }
        return result;
    }


    IRResult IRGenerator::generateBreak(
        const ast::BreakExpr& expr,
        FunctionContext& context
    ) {
        const semantic::BreakInfo& info = info_.control_flow.getBreak(expr.node_id);

        LoopFrame frame = context.loops.back();

        if (info.has_value) {
            IRResult value = emitOperand(
                *expr.value, expr.node_id,
                semantic::AdjustmentRole::BreakValue, 0, context
            );
            if (!value.falls_through) return value;

            if (frame.has_result_slot) {
                context.builder.createStore(value.value, frame.result_slot.address);
            }
        }

        // break 后块的执行路径终结
        context.builder.createBr(frame.break_target);
        IRResult result;
        result.falls_through = false;
        return result;
    }


    IRResult IRGenerator::generateContinue(
        const ast::ContinueExpr&,
        FunctionContext& context
    ) {// continue跳到下一轮开始的位置
    
        BlockId target = context.loops.back().continue_target;
        context.builder.createBr(target);

        IRResult result;
        result.falls_through = false;
        return result;
    }


    IRResult IRGenerator::generateCall(
        const ast::CallExpr& expr,
        FunctionContext& context
    ) {
        const semantic::CallResolution& call = info_.calls.get(expr.node_id);

        // 内置函数没有用户函数编号，先生成实参并走内置分派。
        if (call.kind == semantic::CallKind::Builtin) {
            std::vector<IRValue> arguments(call.arguments.size());

            for (std::size_t i = 0; i < call.arguments.size(); ++i) {
                IRResult argument = emitOperand(
                    *expr.arguments[i], expr.node_id,
                    semantic::AdjustmentRole::CallArgument, i, context
                );
                if (!argument.falls_through) return argument;
                arguments[call.arguments[i].parameter_index] = argument.value;
            }

            return generateBuiltin(call, arguments, context);
        }

        // 通过 FunctionSymbolId 找到函数声明
        const semantic::FunctionInfo& function_info = info_.symbols.getFunction(call.function_id);

        FunctionId function_id = functions_.at(function_info.declaration_node);

        // 按照函数签名准备实参
        std::vector<IRValue> arguments(module_.functions.at(function_id).parameters.size());

        for (std::size_t i = 0; i < call.arguments.size(); ++i) {

            IRResult argument = emitOperand(
                *expr.arguments[i],
                expr.node_id,
                semantic::AdjustmentRole::CallArgument,
                i,
                context
            );

            if (!argument.falls_through) return argument;

            arguments[call.arguments[i].parameter_index] = argument.value;
        }

        const IRFunction& function = module_.functions.at(function_id);
        // 创建函数地址并生成LLVM
        IRValue callee;
        callee.kind = IRValueKind::Global;
        callee.type.kind = IRTypeKind::Pointer;
        callee.name = function.name;

        IRValue value = context.builder.createCall(
            callee,
            function.return_type,
            arguments
        );

        IRResult result;

        // Never 函数调用后不能继续执行
        if (call.return_type.isNever()) {
            context.builder.createUnreachable();
            result.falls_through = false;
            return result;
        }

        if (function.return_type.kind != IRTypeKind::Void) {
            result.has_value = true;
            result.value = value;
        }

        return result;
    }

    IRResult IRGenerator::generateMethodCall(
        const ast::MethodCallExpr& expr,
        FunctionContext& context
    ) {
        const semantic::CallResolution& call =
            info_.calls.get(expr.node_id);

        // 方法形式的内置调用：receiver 在参数0，普通参数依次排列。
        if (call.kind == semantic::CallKind::Builtin) {
            std::vector<IRValue> arguments(call.arguments.size() + 1);

            IRResult receiver = emitOperand(
                *expr.receiver, expr.node_id,
                semantic::AdjustmentRole::MethodReceiver, 0, context
            );
            if (!receiver.falls_through) return receiver;
            arguments[call.receiver_argument_index] = receiver.value;

            for (std::size_t i = 0; i < call.arguments.size(); ++i) {
                IRResult argument = emitOperand(
                    *expr.arguments[i], expr.node_id,
                    semantic::AdjustmentRole::CallArgument, i, context
                );
                if (!argument.falls_through) return argument;
                arguments[call.arguments[i].parameter_index] = argument.value;
            }

            return generateBuiltin(call, arguments, context);
        }

        const semantic::FunctionInfo& function_info =
            info_.symbols.getFunction(call.function_id);

        FunctionId function_id =
            functions_.at(function_info.declaration_node);

        std::vector<IRValue> arguments(module_.functions.at(function_id).parameters.size());

        // 生成 receiver
        IRResult receiver = emitOperand(
            *expr.receiver,
            expr.node_id,
            semantic::AdjustmentRole::MethodReceiver,
            0,
            context
        );

        if (!receiver.falls_through) return receiver;

        // receiver 是方法的第一个参数
        arguments[call.receiver_argument_index] = receiver.value;

        // 生成普通实参
        for (std::size_t i = 0; i < call.arguments.size(); ++i) {

            IRResult argument = emitOperand(
                *expr.arguments[i],
                expr.node_id,
                semantic::AdjustmentRole::CallArgument,
                i, context
            );

            if (!argument.falls_through) return argument;

            arguments[call.arguments[i].parameter_index] = argument.value;
        }

        const IRFunction& function = module_.functions.at(function_id);
        // 创建函数地址
        IRValue callee;
        callee.kind = IRValueKind::Global;
        callee.type.kind = IRTypeKind::Pointer;
        callee.name = function.name;

        // 生成调用
        IRValue value = context.builder.createCall(
            callee,
            function.return_type,
            arguments
        );

        IRResult result;

        if (call.return_type.isNever()) {
            context.builder.createUnreachable();
            result.falls_through = false;
            return result;
        }

        if (function.return_type.kind != IRTypeKind::Void) {
            result.has_value = true;
            result.value = value;
        }

        return result;
    }

    
    
    IRResult IRGenerator::generateBuiltin(
        const semantic::CallResolution& call,
        const std::vector<IRValue>& arguments,
        FunctionContext& context
    ) {
        IRResult result;

        IRType i32 = IRHelper::integerType(32);
        IRType ptr = IRHelper::pointerType();

        switch (call.builtin) {

            case semantic::BuiltinKind::GetI32:
                result.value = context.builder.createCall(
                    IRHelper::runtimeFunction("get_i32"), i32, {}
                );
                result.has_value = true;
                return result;

            case semantic::BuiltinKind::PrintI32:
                context.builder.createCall(
                    IRHelper::runtimeFunction("print_i32"),
                    IRHelper::voidType(),
                    {arguments[0]}
                );
                return result;

            case semantic::BuiltinKind::PrintlnI32:
                context.builder.createCall(
                    IRHelper::runtimeFunction("println_i32"),
                    IRHelper::voidType(),
                    {arguments[0]}
                );
                return result;

            case semantic::BuiltinKind::BoxNew: {
                const semantic::Type& element_type =
                    *call.return_type.inner;

                std::size_t size = sizeOf(element_type);
                if (size == 0) size = 1;

                IRValue address = context.builder.createCall(
                    IRHelper::runtimeFunction("__rx_alloc"),
                    ptr,
                    {
                        integerConstant(size),
                        integerConstant(alignOf(element_type))
                    }
                );

                if (!element_type.isUnit()) {
                    context.builder.createStore(
                        arguments[0], address
                    );
                }

                result.value = address;
                result.has_value = true;
                return result;
            }

            // Vec::new()
            case semantic::BuiltinKind::VecNew: {
                const semantic::Type& element_type =
                    *call.return_type.inner;

                result.value = context.builder.createCall(
                    IRHelper::runtimeFunction("__rx_vec_new"),
                    ptr,
                    {
                        integerConstant(sizeOf(element_type)),
                        integerConstant(alignOf(element_type))
                    }
                );

                result.has_value = true;
                return result;
            }

            // Vec::len() / Vec::is_empty()
            case semantic::BuiltinKind::VecLen:
            case semantic::BuiltinKind::VecIsEmpty: {
                IRValue receiver =
                    arguments[call.receiver_argument_index];

                // receiver 是 &Vec<T>，先读取 Vec Header 指针
                IRValue vec = context.builder.createLoad(
                    ptr, receiver
                );

                // Header = { ptr data, i32 len, i32 cap }
                IRType header;
                header.kind = IRTypeKind::LiteralStruct;
                header.fields = {ptr, i32, i32};

                IRValue length_address =
                    context.builder.createGEP(
                        header,
                        vec,
                        {integerConstant(0), integerConstant(1)}
                    );

                IRValue length = context.builder.createLoad(
                    i32, length_address
                );

                if (call.builtin == semantic::BuiltinKind::VecLen) {
                    result.value = length;
                }
                else {
                    result.value = context.builder.createICmp(
                        IRPredicate::EQ,
                        length,
                        integerConstant(0)
                    );
                }

                result.has_value = true;
                return result;
            }

            // Vec::push(value)
            case semantic::BuiltinKind::VecPush: {
                IRValue receiver =
                    arguments[call.receiver_argument_index];

                IRValue vec = context.builder.createLoad(
                    ptr, receiver
                );

                const semantic::Type& element_type =
                    *call.receiver_type.inner->inner;

                // 将待插入元素暂存到内存
                IRType ir_element = lowerType(element_type);
                if (element_type.isUnit()) {
                    ir_element = IRHelper::integerType(8);
                }

                IRValue element_address =
                    context.builder.createAlloca(ir_element);

                if (!element_type.isUnit()) {
                    context.builder.createStore(
                        arguments[1], element_address
                    );
                }

                context.builder.createCall(
                    IRHelper::runtimeFunction("__rx_vec_push"),
                    IRHelper::voidType(),
                    {
                        vec,
                        element_address,
                        integerConstant(sizeOf(element_type)),
                        integerConstant(alignOf(element_type))
                    }
                );

                return result;
            }

            // Vec::remove(index)
            case semantic::BuiltinKind::VecRemove: {
                IRValue receiver =
                    arguments[call.receiver_argument_index];

                IRValue vec = context.builder.createLoad(
                    ptr, receiver
                );

                const semantic::Type& element_type =
                    call.return_type;

                IRType ir_element = lowerType(element_type);
                if (element_type.isUnit()) {
                    ir_element = IRHelper::integerType(8);
                }

                // Runtime 将删除的元素写到这里
                IRValue element_address =
                    context.builder.createAlloca(ir_element);

                context.builder.createCall(
                    IRHelper::runtimeFunction("__rx_vec_remove"),
                    IRHelper::voidType(),
                    {
                        vec,
                        arguments[1],
                        element_address,
                        integerConstant(sizeOf(element_type))
                    }
                );

                if (!element_type.isUnit()) {
                    result.value = context.builder.createLoad(
                        ir_element,
                        element_address
                    );
                    result.has_value = true;
                }

                return result;
            }

            case semantic::BuiltinKind::ArrayLen: {
                const semantic::Type& array_type =
                    *call.receiver_type.inner;

                result.value = integerConstant(
                    array_type.array_length
                );
                result.has_value = true;
                return result;
            }

            case semantic::BuiltinKind::Clone: {
                if (call.return_type.isUnit()) return result;

                IRValue receiver =
                    arguments[call.receiver_argument_index];

                IRValue value = context.builder.createLoad(
                    lowerType(call.return_type),
                    receiver
                );

                return emitClone(
                    value,
                    call.return_type,
                    context
                );
            }

            default:
                throw std::runtime_error("generateBuiltin");
        }
    }


}
