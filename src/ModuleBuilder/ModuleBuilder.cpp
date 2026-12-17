#include "ModuleBuilder.h"

#include "Error.h"
#include "Logger.h"
#include "Module/Module.h"
#include "Scope.h"
#include "WrappedValue.h"

#include "Parser/Statement/StatementAssignment.h"
#include "Parser/Statement/StatementBlob.h"
#include "Parser/Statement/StatementBlobDeclaration.h"
#include "Parser/Statement/StatementBlock.h"
#include "Parser/Statement/StatementEnum.h"
#include "Parser/Statement/StatementExchange.h"
#include "Parser/Statement/StatementExpression.h"
#include "Parser/Statement/StatementFunction.h"
#include "Parser/Statement/StatementFunctionDeclaration.h"
#include "Parser/Statement/StatementMetaExternFunction.h"
#include "Parser/Statement/StatementMetaExternVariable.h"
#include "Parser/Statement/StatementProto.h"
#include "Parser/Statement/StatementProtoDeclaration.h"
#include "Parser/Statement/StatementRawFunction.h"
#include "Parser/Statement/StatementRepeat.h"
#include "Parser/Statement/StatementReturn.h"
#include "Parser/Statement/StatementVariable.h"
#include "Parser/Statement/StatementVariableDeclaration.h"

#include "Parser/Expression/ExpressionBinary.h"
#include "Parser/Expression/ExpressionBlock.h"
#include "Parser/Expression/ExpressionCall.h"
#include "Parser/Expression/ExpressionCast.h"
#include "Parser/Expression/ExpressionChained.h"
#include "Parser/Expression/ExpressionCompositeLiteral.h"
#include "Parser/Expression/ExpressionGrouping.h"
#include "Parser/Expression/ExpressionIfElse.h"
#include "Parser/Expression/ExpressionLiteral.h"
#include "Parser/Expression/ExpressionMatch.h"
#include "Parser/Expression/ExpressionUnary.h"
#include "Parser/Expression/ExpressionValue.h"

#include "Parser/ValueType/ValueType.h"
#include "Parser/ValueType/ValueTypeBoxed.h"
#include "Parser/ValueType/ValueTypeBlob.h"
#include "Parser/ValueType/ValueTypeComposite.h"
#include "Parser/ValueType/ValueTypeData.h"
#include "Parser/ValueType/ValueTypeEnumField.h"
#include "Parser/ValueType/ValueTypeFun.h"
#include "Parser/ValueType/ValueTypeProto.h"
#include "Parser/ValueType/ValueTypePtr.h"
#include "Parser/ValueType/ValueTypeSimple.h"

#include "Parser/Pattern.h"

using namespace std;

// MARK: - Public

ModuleBuilder::ModuleBuilder(
    const string &defaultModuleName,
    llvm::Triple::ArchType archType,
    llvm::DataLayout dataLayout,
    llvm::CallingConv::ID callingConvention,
    shared_ptr<Module> module
):
defaultModuleName(defaultModuleName),
archType(archType),
callingConvention(callingConvention),
module(module) {
    int intSize = dataLayout.getLargestLegalIntTypeSizeInBits();
    int pointerSize = dataLayout.getPointerSizeInBits();

    context = make_shared<llvm::LLVMContext>();
    llvmModule = make_shared<llvm::Module>(module->getName(), *context);
    llvmModule->setDataLayout(dataLayout);
    builder = make_shared<llvm::IRBuilder<>>(*context);

    typeVoid = llvm::Type::getVoidTy(*context);
    typeBool = llvm::Type::getInt1Ty(*context);

    typeInt = llvm::Type::getIntNTy(*context, intSize);
    typeI8 = llvm::Type::getInt8Ty(*context);
    typeI16 = llvm::Type::getInt16Ty(*context);
    typeI32 = llvm::Type::getInt32Ty(*context);
    typeI64 = llvm::Type::getInt64Ty(*context);

    typeF32 = llvm::Type::getFloatTy(*context);
    typeF64 = llvm::Type::getDoubleTy(*context);
    typeFloat = llvm::Type::getFloatTy(*context);

    typePtr = llvm::PointerType::get(*context, 0);
    typePtrInt = llvm::Type::getIntNTy(*context, pointerSize);

    // Boxed type shold be big enough to store native pointer or integer
    int boxedSize;
    if (pointerSize > intSize)
        boxedSize = pointerSize;
    else
        boxedSize = intSize;
    typeBoxed = llvm::Type::getIntNTy(*context, boxedSize);

    // Enum is a struct of an identifying int and a boxed
    vector<llvm::Type *> enumStructTypes;
    enumStructTypes.push_back(typeInt);
    enumStructTypes.push_back(typeBoxed);

    this->typeEnumStruct = llvm::StructType::create(*context, "enum");
    this->typeEnumStruct->setBody(enumStructTypes, false);

    // callback for wrapped value
    WrappedValue::setup(
        llvmModule,
        builder,
        [this](shared_ptr<ValueType> valueType, bool shouldUnbox) {
            return llvmTypeForValueType(valueType, shouldUnbox);
        },
        [this](llvm::Type* type, string identifier) {
            return buildAlloca(type, identifier);
        }
    );
}

shared_ptr<llvm::Module> ModuleBuilder::getLlvmModule() {
    scope = make_shared<Scope>();

    // statements (except for blob functions)
    for (shared_ptr<Statement> headerStatement : module->getStatements())
        buildStatement(headerStatement);

    // build blob functions
    for (shared_ptr<Statement> headerStatement : module->getStatements()) {
        if (shared_ptr<StatementBlob> statementBlob = dynamic_pointer_cast<StatementBlob>(headerStatement)) {
            for (shared_ptr<StatementFunction> statementFunction : statementBlob->getStatementFunctions()) {
                buildStatement(statementFunction);
            }
        }
    }

    // verify LLVM Module (only if there are no other errors, not to pollute the output)
    if (errors.empty()) {
        string errorMessage;
        llvm::raw_string_ostream llvmErrorMessage(errorMessage);
        if (llvm::verifyModule(*llvmModule, &llvmErrorMessage)) {
            if (errorMessage.at(errorMessage.length() - 1) == '\n')
                errorMessage = errorMessage.substr(0, errorMessage.length() - 1);
            markModuleError(errorMessage);
        }
    }

    if (!errors.empty()) {
        for (shared_ptr<Error> &error : errors)
            Logger::print(error);
        exit(1);
    }

    return llvmModule;
}

// MARK: - Private

// Statements

void ModuleBuilder::buildStatement(shared_ptr<Statement> statement) {
    switch (statement->getKind()) {
        case StatementKind::ASSIGNMENT: {
            buildStatement(dynamic_pointer_cast<StatementAssignment>(statement));
            return;
        }
        case StatementKind::BLOB: {
            buildStatement(dynamic_pointer_cast<StatementBlob>(statement));
            return;
        }
        case StatementKind::BLOB_DECLARATION: {
            buildStatement(dynamic_pointer_cast<StatementBlobDeclaration>(statement));
            return;
        }
        case StatementKind::BLOCK: {
            buildStatement(dynamic_pointer_cast<StatementBlock>(statement));
            return;
        }
        case StatementKind::ENUM: {
            buildStatement(dynamic_pointer_cast<StatementEnum>(statement));
            return;
        }
        case StatementKind::EXCHANGE: {
            buildStatement(dynamic_pointer_cast<StatementExchange>(statement));
            return;
        }
        case StatementKind::EXPRESSION: {
            buildStatement(dynamic_pointer_cast<StatementExpression>(statement));
            return;
        }
        case StatementKind::FUNCTION: {
            buildStatement(dynamic_pointer_cast<StatementFunction>(statement));
            return;
        }
        case StatementKind::FUNCTION_DECLARATION: {
            buildStatement(dynamic_pointer_cast<StatementFunctionDeclaration>(statement));
            return;
        }
        case StatementKind::META_EXTERN_FUNCTION: {
            buildStatement(dynamic_pointer_cast<StatementMetaExternFunction>(statement));
            return;
        }
        case StatementKind::META_EXTERN_VARIABLE: {
            buildStatement(dynamic_pointer_cast<StatementMetaExternVariable>(statement));
            return;
        }
        case StatementKind::PROTO: {
            buildStatement(dynamic_pointer_cast<StatementProto>(statement));
            return;
        }
        case StatementKind::PROTO_DECLARATION: {
            buildStatement(dynamic_pointer_cast<StatementProtoDeclaration>(statement));
            return;
        }
        case StatementKind::RAW_FUNCTION: {
            buildStatement(dynamic_pointer_cast<StatementRawFunction>(statement));
            return;
        }
        case StatementKind::REPEAT: {
            buildStatement(dynamic_pointer_cast<StatementRepeat>(statement));
            return;
        }
        case StatementKind::RETURN: {
            buildStatement(dynamic_pointer_cast<StatementReturn>(statement));
            return;
        }
        case StatementKind::VARIABLE: {
            buildStatement(dynamic_pointer_cast<StatementVariable>(statement));
            return;
        }
        case StatementKind::VARIABLE_DECLARATION: {
            buildStatement(dynamic_pointer_cast<StatementVariableDeclaration>(statement));
            return;
        }
        default:
            break;
    }

    markErrorUnexpected(statement->getLocation(), "statement");
}

void ModuleBuilder::buildStatement(shared_ptr<StatementAssignment> statementAssignment) {
    shared_ptr<WrappedValue> targetWrappedValue = wrappedValueForExpression(statementAssignment->getExpressionChained());
    if (targetWrappedValue == nullptr)
        return;

    buildAssignment(targetWrappedValue, statementAssignment->getValueExpression());
}

void ModuleBuilder::buildStatement(shared_ptr<StatementBlob> statementBlob) {
    // symbol name
    string symbolName = statementBlob->getSymbolName()->getName();
    if (statementBlob->getSymbolName()->getModuleName() != defaultModuleName)
        symbolName = statementBlob->getSymbolName()->getGlobalName();

    // packed symbol name
    string pakcedSymbolName = statementBlob->getPackedSymbolName()->getName();
    if (statementBlob->getPackedSymbolName()->getModuleName() != defaultModuleName)
        pakcedSymbolName = statementBlob->getPackedSymbolName()->getGlobalName();

    llvm::StructType *structType = scope->getStructType(statementBlob->getSymbolName()->getGlobalName());
    llvm::StructType *packedStructType = scope->getStructType(statementBlob->getPackedSymbolName()->getGlobalName());
    if (structType == nullptr || packedStructType == nullptr) {
        markErrorNotDeclared(nullptr, format("blob \"{}\"", statementBlob->getSymbolName()->getGlobalName()));
        return;
    }

    // Generate types for body
    vector<string> fieldNames;
    vector<llvm::Type *> types;
    for (const pair<string, shared_ptr<ValueType>> &field: statementBlob->getFields()) {
        fieldNames.push_back(field.first);
        llvm::Type *type = llvmTypeForValueType(field.second);
        if (type == nullptr)
            return;
        types.push_back(type);
    }

    structType->setBody(types, false);
    packedStructType->setBody(types, true);

    scope->setStruct(statementBlob->getSymbolName()->getGlobalName(), structType, fieldNames);
    scope->setStruct(statementBlob->getPackedSymbolName()->getGlobalName(), packedStructType, fieldNames);
}

void ModuleBuilder::buildStatement(shared_ptr<StatementBlobDeclaration> statementBlobDeclaration) {
    // symbol name
    string symbolName = statementBlobDeclaration->getSymbolName()->getName();
    if (statementBlobDeclaration->getSymbolName()->getModuleName() != defaultModuleName)
        symbolName = statementBlobDeclaration->getSymbolName()->getGlobalName();

    // packed symbol name
    string packedSymbolName = statementBlobDeclaration->getPackedSymbolName()->getName();
    if (statementBlobDeclaration->getPackedSymbolName()->getModuleName() != defaultModuleName)
        packedSymbolName = statementBlobDeclaration->getPackedSymbolName()->getGlobalName();

    llvm::StructType *structType = llvm::StructType::create(*context, symbolName);
    llvm::StructType *packedStructType = llvm::StructType::create(*context, packedSymbolName);

    scope->setStruct(statementBlobDeclaration->getSymbolName()->getGlobalName(), structType, {});
    scope->setStruct(statementBlobDeclaration->getPackedSymbolName()->getGlobalName(), packedStructType, {});
}

void ModuleBuilder::buildStatement(shared_ptr<StatementBlock> statementBlock) {
    for (shared_ptr<Statement> &innerStatement : statementBlock->getStatements()) {
        buildStatement(innerStatement);
        // skip any statements after a retrun (they wont' get exectuted anyway)
        if (innerStatement->getKind() == StatementKind::RETURN)
            return;
    }
}

void ModuleBuilder::buildStatement(shared_ptr<StatementEnum> statementEnum) {
    // linkage
    llvm::GlobalValue::LinkageTypes linkage = llvm::GlobalValue::LinkageTypes::InternalLinkage;
    if (statementEnum->getIsVisibleOutside())
        linkage = llvm::GlobalValue::LinkageTypes::ExternalLinkage;

    // Register enum field tag values
    for (const EnumField &field : statementEnum->getFields()) {
        shared_ptr<WrappedValue> constantWrappedValue = wrappedValueForExpression(field.tagExpression);
        if (constantWrappedValue == nullptr)
            return;
        llvm::Constant *tagValue = constantWrappedValue->getConstantValue();
        scope->setEnumFieldTagValue(field.symbolName->getGlobalName(), tagValue);
    }
}

void ModuleBuilder::buildStatement(std::shared_ptr<StatementExchange> statementExchange) {
    shared_ptr<WrappedValue> leftWrappedValue = wrappedValueForExpression(statementExchange->getLeftExpression());
    shared_ptr<WrappedValue> rightWrappedValue = wrappedValueForExpression(statementExchange->getRightExpression());
    if (leftWrappedValue == nullptr || rightWrappedValue == nullptr)
        return;

    llvm::AllocaInst *tempAlloca = builder->CreateAlloca(leftWrappedValue->getType());
    builder->CreateStore(leftWrappedValue->getValue(), tempAlloca);
    llvm::Value *tempValue = builder->CreateLoad(leftWrappedValue->getType(), tempAlloca);

    builder->CreateStore(rightWrappedValue->getValue(), leftWrappedValue->getPointerValue());
    builder->CreateStore(tempValue, rightWrappedValue->getPointerValue());
}

void ModuleBuilder::buildStatement(shared_ptr<StatementExpression> statementExpression) {
    // ignore result
    wrappedValueForExpression(statementExpression->getExpression());
}

void ModuleBuilder::buildStatement(shared_ptr<StatementFunction> statementFunction) {
    // Check if declared
    llvm::Function *fun = scope->getFunction(statementFunction->getGlobalName());
    if (fun == nullptr) {
        markErrorNotDeclared(statementFunction->getLocation(), format("function \"{}\"", statementFunction->getGlobalName()));
        return;
    }

    // define function body
    this->currentInitBlock = llvm::BasicBlock::Create(*context, format("{}_init_block", statementFunction->getGlobalName()), fun);
    llvm::BasicBlock *bodyBlock = llvm::BasicBlock::Create(*context, format("{}_body_block", statementFunction->getGlobalName()), fun);

    builder->SetInsertPoint(bodyBlock);
    scope->pushLevel();

    // build arguments
    for (int i=0; i<statementFunction->getArguments().size(); i++) {
        pair<string, shared_ptr<ValueType>> argument = statementFunction->getArguments().at(i);

        llvm::Argument *funArgument = fun->getArg(i);
        funArgument->setName(format("arg_{}", argument.first));

        // allocate argument
        llvm::Type *funArgumentType = llvmTypeForValueType(argument.second, false);
        if (funArgumentType == nullptr)
            return;
        llvm::AllocaInst *alloca = buildAlloca(funArgumentType, format("a_arg_{}", argument.first));
        llvm::StoreInst *store = builder->CreateStore(funArgument, alloca);
        if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(argument.second))
            store->setVolatile(valueTypePtr->getIsVolatile());

        scope->setWrappedValue(
            argument.first,
            WrappedValue::wrappedValue(alloca, argument.second)
        );
    }

    // build function body
    int errorsCount = this->errors.size();
    buildStatement(statementFunction->getStatementBlock());
    // if any additional errors have been generated, bail out
    if (this->errors.size() > errorsCount)
        return;

    // Remove extranouse block after the last return statement
    builder->GetInsertBlock()->eraseFromParent();

    scope->popLevel();

    // join init block with the body block
    builder->SetInsertPoint(this->currentInitBlock);
    builder->CreateBr(bodyBlock);

    builder->SetInsertPoint((llvm::BasicBlock*)nullptr);
    this->currentInitBlock = nullptr;

    // Set attributes
    fun->addFnAttr(llvm::Attribute::NoUnwind);

    if (!statementFunction->getIsVisibleOutside())
        fun->setUnnamedAddr(llvm::GlobalValue::UnnamedAddr::Local);

    // verify function
    string errorMessage;
    llvm::raw_string_ostream llvmErrorMessage(errorMessage);
    if (llvm::verifyFunction(*fun, &llvmErrorMessage)) {
        if (errorMessage.at(errorMessage.length() - 1) == '\n')
            errorMessage = errorMessage.substr(0, errorMessage.length() - 1);
        markFunctionError(statementFunction->getName(), errorMessage);
    }
}

void ModuleBuilder::buildStatement(shared_ptr<StatementFunctionDeclaration> statementFunctionDeclaration) {
    // symbol name
    string symbolName = statementFunctionDeclaration->getName();
    if (statementFunctionDeclaration->getModuleName() != defaultModuleName)
        symbolName = statementFunctionDeclaration->getGlobalName();

    // arguments
    vector<llvm::Type *> funArgTypes;
    for (const pair<string, shared_ptr<ValueType>> &argument : statementFunctionDeclaration->getArguments()) {
        llvm::Type *funArgType = llvmTypeForValueType(argument.second);
        if (funArgType == nullptr)
            return;
        funArgTypes.push_back(funArgType);
    }

    // return type
    llvm::Type *funReturnType = llvmTypeForValueType(statementFunctionDeclaration->getReturnValueType());
    if (funReturnType == nullptr)
        return;

    // linkage
    llvm::GlobalValue::LinkageTypes funLinkage = statementFunctionDeclaration->getIsVisibleOutside() ?
        llvm::GlobalValue::LinkageTypes::ExternalLinkage :
        llvm::GlobalValue::LinkageTypes::InternalLinkage;

    // build function declaration
    llvm::FunctionType *funType = llvm::FunctionType::get(funReturnType, funArgTypes, false);
    llvm::Function *fun = llvm::Function::Create(funType, funLinkage, symbolName, *llvmModule);
    fun->setCallingConv(callingConvention);

    scope->setFunction(statementFunctionDeclaration->getGlobalName(), fun);
}

void ModuleBuilder::buildStatement(shared_ptr<StatementMetaExternFunction> statementMetaExternFunction) {
    // arguments
    vector<llvm::Type *> funArgTypes;
    for (const pair<string, shared_ptr<ValueType>> &argument : statementMetaExternFunction->getArguments()) {
        llvm::Type *funArgType = llvmTypeForValueType(argument.second);
        if (funArgType == nullptr)
            return;
        funArgTypes.push_back(funArgType);
    }

    // return type
    llvm::Type *funReturnType = llvmTypeForValueType(statementMetaExternFunction->getReturnValueType());
    if (funReturnType == nullptr)
        return;

    // build function declaration
    llvm::FunctionType *funType = llvm::FunctionType::get(funReturnType, funArgTypes, false);
    llvm::Function *fun = llvm::Function::Create(
        funType,
        llvm::GlobalValue::LinkageTypes::ExternalLinkage,
        statementMetaExternFunction->getSymbolName(),
        *llvmModule
    );
    fun->setCallingConv(callingConvention);

    scope->setFunction(statementMetaExternFunction->getGlobalName(), fun);
}

void ModuleBuilder::buildStatement(shared_ptr<StatementMetaExternVariable> statementMetaExternVariable) {
    // type
    llvm::Type *type = llvmTypeForValueType(statementMetaExternVariable->getValueType());
    if (type == nullptr)
        return;

    llvm::GlobalVariable *global = new llvm::GlobalVariable(
        *llvmModule,
        type,
        false,
        llvm::GlobalValue::LinkageTypes::ExternalLinkage,
        nullptr,
        statementMetaExternVariable->getSymbolName()
    );

    // register
    scope->setWrappedValue(
        statementMetaExternVariable->getGlobalIdentifier(),
        WrappedValue::wrappedValue(global, statementMetaExternVariable->getValueType())
    );
}

void ModuleBuilder::buildStatement(shared_ptr<StatementProto> statementProto) {
    // symbol name
    string symbolName = statementProto->getSymbolName()->getName();
    if (statementProto->getSymbolName()->getModuleName() != defaultModuleName)
        symbolName = statementProto->getSymbolName()->getGlobalName();

    llvm::StructType *structType = scope->getProtoStructType(statementProto->getSymbolName()->getGlobalName());
    if (structType == nullptr) {
        markErrorNotDeclared(nullptr, format("proto \"{}\"", symbolName));
        return;
    }

    // Generate types for body (and convert them to pointers) and keep each member type
    vector<pair<string, shared_ptr<ValueType>>> members;
    vector<llvm::Type *> types;

    // first add pointer to the implementation
    types.push_back(typePtr);

    // then pointers to all the variables
    for (shared_ptr<StatementVariableDeclaration> statementVariableDeclaration : statementProto->getStatementVariableDeclarations()) {
        shared_ptr<ValueType> valueType = make_shared<ValueTypePtr>(statementVariableDeclaration->getValueType(), false, statementVariableDeclaration->getLocation());
        members.push_back(pair(statementVariableDeclaration->getIdentifier(), valueType));
        llvm::Type *type = llvmTypeForValueType(valueType);
        if (type == nullptr)
            return;
        types.push_back(type);
    }

    // and then pointers to the functions
    for (shared_ptr<StatementFunctionDeclaration> statementFunctionDeclaration : statementProto->getStatementFunctionDeclarations()) {
        shared_ptr<ValueType> valueType = make_shared<ValueTypePtr>(statementFunctionDeclaration->getValueType(), false, statementFunctionDeclaration->getLocation());
        members.push_back(pair(statementFunctionDeclaration->getName(), valueType));
        llvm::Type *type = llvmTypeForValueType(valueType);
        if (type == nullptr)
            return;
        types.push_back(type);
    }

    structType->setBody(types, false);
    scope->setProtoStructType(statementProto->getSymbolName()->getGlobalName(), structType, members);
}

void ModuleBuilder::buildStatement(shared_ptr<StatementProtoDeclaration> statementProtoDeclaration) {
    // symbol name
    string symbolName = statementProtoDeclaration->getSymbolName()->getName();
    if (statementProtoDeclaration->getSymbolName()->getModuleName() != defaultModuleName)
        symbolName = statementProtoDeclaration->getSymbolName()->getGlobalName();

    llvm::StructType *structType = llvm::StructType::create(*context, symbolName);
    scope->setProtoStructType(statementProtoDeclaration->getSymbolName()->getGlobalName(), structType, {});
}

void ModuleBuilder::buildStatement(shared_ptr<StatementRawFunction> statementRawFunction) {
    // function types
    llvm::Type *funReturnType = llvmTypeForValueType(statementRawFunction->getReturnValueType());
    if (funReturnType == nullptr)
        return;

    vector<llvm::Type *> funArgumentTypes;
    for (pair<string, shared_ptr<ValueType>> &argument : statementRawFunction->getArguments()) {
        llvm::Type *funArgumentType = llvmTypeForValueType(argument.second);
        if (funArgumentType == nullptr)
            return;
        funArgumentTypes.push_back(funArgumentType);
    }

    // remove spaces from constraints since LLVM doesn't like time (sometimes)
    string constraints = statementRawFunction->getConstraints();
    erase(constraints, ' ');

    // build function declaration & body
    llvm::FunctionType *funType = llvm::FunctionType::get(funReturnType, funArgumentTypes, false);
    if(llvm::InlineAsm::verify(funType, constraints)) {
        markErrorInvalidConstraints(
            statementRawFunction->getLocation(),
            statementRawFunction->getGlobalName(),
            constraints
        );
        return;
    }
    llvm::InlineAsm *rawFun;

    if (archType == llvm::Triple::ArchType::x86 || archType == llvm::Triple::ArchType::x86_64) {
        rawFun = llvm::InlineAsm::get(
            funType,
            statementRawFunction->getRawSource(),
            constraints,
            true,
            false,
            llvm::InlineAsm::AsmDialect::AD_Intel
        );
    } else {
        rawFun = llvm::InlineAsm::get(
            funType,
            statementRawFunction->getRawSource(),
            constraints,
            true,
            false
        );
    }

    scope->setInlineAsm(statementRawFunction->getGlobalName(), rawFun);
}

void ModuleBuilder::buildStatement(shared_ptr<StatementRepeat> statementRepeat) {
    shared_ptr<Statement> initStatement = statementRepeat->getInitStatement();
    shared_ptr<Statement> postStatement = statementRepeat->getPostStatement();
    shared_ptr<StatementBlock> bodyStatement = statementRepeat->getBodyBlockStatement();
    shared_ptr<Expression> preExpression = statementRepeat->getPreConditionExpression();
    shared_ptr<Expression> postExpression = statementRepeat->getPostConditionExpression();

    llvm::Function *fun = builder->GetInsertBlock()->getParent();
    llvm::BasicBlock *preBlock = llvm::BasicBlock::Create(*context, "loop_pre", fun);
    llvm::BasicBlock *bodyBlock = llvm::BasicBlock::Create(*context, "loop_body");
    llvm::BasicBlock *afterBlock = llvm::BasicBlock::Create(*context, "loop_post");

    scope->pushLevel();

    // loop init
    if (initStatement != nullptr)
        buildStatement(statementRepeat->getInitStatement());

    builder->CreateBr(preBlock);

    // pre condition
    builder->SetInsertPoint(preBlock);
    if (preExpression != nullptr) {
        llvm::Value *preConditionValue = wrappedValueForExpression(preExpression)->getValue();
        builder->CreateCondBr(preConditionValue, bodyBlock, afterBlock);
    } else {
        builder->CreateBr(bodyBlock);
    }

    // body
    fun->insert(fun->end(), bodyBlock);
    builder->SetInsertPoint(bodyBlock);

    buildStatement(bodyStatement);

    // post statement
    if (postStatement != nullptr)
        buildStatement(postStatement);

    // post condition
    if (postExpression != nullptr) {
        llvm::Value *postConditionValue = wrappedValueForExpression(postExpression)->getValue();
        builder->CreateCondBr(postConditionValue, preBlock, afterBlock);
    } else {
        builder->CreateBr(preBlock);
    }

    // loop post
    fun->insert(fun->end(), afterBlock);
    builder->SetInsertPoint(afterBlock);

    scope->popLevel();
}

void ModuleBuilder::buildStatement(shared_ptr<StatementReturn> statementReturn) {
    llvm::BasicBlock *basicBlock = builder->GetInsertBlock();

    if (!statementReturn->getExpression()->getValueType()->isEqual(ValueTypeSimple::NONE)) {
        shared_ptr<WrappedValue> returnWrappedValue = wrappedValueForExpression(statementReturn->getExpression());
        if (returnWrappedValue == nullptr)
            return;
        builder->CreateRet(returnWrappedValue->getValue());
    } else {
        builder->CreateRetVoid();
    }

    // Create a new block in case the return is not the last statement
    llvm::BasicBlock *afterReturnBlock = llvm::BasicBlock::Create(*context, "afterReturnBlock");
    llvm::Function *fun = basicBlock->getParent();
    fun->insert(fun->end(), afterReturnBlock);
    builder->SetInsertPoint(afterReturnBlock);
}

void ModuleBuilder::buildStatement(shared_ptr<StatementVariable> statementVariable) {
    if (statementVariable->getIsRoot())
        buildGlobalVariable(statementVariable);
    else
        buildLocalVariable(statementVariable);
}

void ModuleBuilder::buildStatement(shared_ptr<StatementVariableDeclaration> statementVariableDeclaration) {
    // symbol name
    string symbolName = statementVariableDeclaration->getIdentifier();
    if (statementVariableDeclaration->getModuleName() != defaultModuleName)
        symbolName = statementVariableDeclaration->getGlobalIdentifier();

    // type
    llvm::Type *type = llvmTypeForValueType(statementVariableDeclaration->getValueType());
    if (type == nullptr)
        return;

    // linkage
    llvm::GlobalValue::LinkageTypes linkage = statementVariableDeclaration->getIsVisibleOutside()  ?
        llvm::GlobalValue::LinkageTypes::ExternalLinkage :
        llvm::GlobalValue::LinkageTypes::InternalLinkage;

    llvm::GlobalVariable *global = new llvm::GlobalVariable(*llvmModule, type, false, linkage, nullptr, symbolName);

    // register
    scope->setWrappedValue(
        statementVariableDeclaration->getGlobalIdentifier(),
        WrappedValue::wrappedValue(global, statementVariableDeclaration->getValueType())
    );
}

void ModuleBuilder::buildLocalVariable(shared_ptr<StatementVariable> statementVariable) {
    llvm::Type *type = llvmTypeForValueType(statementVariable->getValueType(), false);
    if (type == nullptr)
        return;
    llvm::AllocaInst *alloca = buildAlloca(type, format("a_{}", statementVariable->getGlobalIdentifier()));

    shared_ptr<WrappedValue> wrappedValue = WrappedValue::wrappedValue(alloca, statementVariable->getValueType());

    // try registering new variable in scope
    scope->setWrappedValue(
        statementVariable->getGlobalIdentifier(),
        wrappedValue
    );

    if (shared_ptr<Expression> valueExpression = statementVariable->getExpression()) {
        buildAssignment(wrappedValue, valueExpression);
    } else {
        llvm::Constant *constantValue = llvm::Constant::getNullValue(type);
        builder->CreateStore(constantValue, alloca);
    }
}

void ModuleBuilder::buildGlobalVariable(shared_ptr<StatementVariable> statementVariable) {
    // symbol name
    string symbolName = statementVariable->getIdentifier();
    if (statementVariable->getModuleName() != defaultModuleName)
        symbolName = statementVariable->getGlobalIdentifier();

    // type
    llvm::Type *type = llvmTypeForValueType(statementVariable->getValueType());
    if (type == nullptr)
        return;

    // linkage
    llvm::GlobalValue::LinkageTypes linkage = llvm::GlobalValue::LinkageTypes::InternalLinkage;
    if (statementVariable->getIsVisibleOutside())
        linkage = llvm::GlobalValue::LinkageTypes::ExternalLinkage;

    // initializer
    llvm::Constant *constantValue = llvm::Constant::getNullValue(type);
    if (statementVariable->getExpression() != nullptr) {
        shared_ptr<WrappedValue> wrappedValue = wrappedValueForExpression(statementVariable->getExpression());
        if (wrappedValue == nullptr || (constantValue = wrappedValue->getConstantValue()) == nullptr) {
            markErrorInvalidConstant(statementVariable->getLocation());
            return;
        }
    }

    llvm::GlobalVariable *global = new llvm::GlobalVariable(*llvmModule, type, false, linkage, constantValue, symbolName);

    // register
    scope->setWrappedValue(
        statementVariable->getGlobalIdentifier(),
        WrappedValue::wrappedValue(global, statementVariable->getValueType())
    );
}

void ModuleBuilder::buildAssignment(shared_ptr<WrappedValue> targetWrappedValue, shared_ptr<Expression> valueExpression) {
    if (targetWrappedValue == nullptr)
        return;

    // data
    if (targetWrappedValue->isArray()) {
        switch (valueExpression->getKind()) {
            // data <- { }
            // copy values from literal expression into an allocated array
            case ExpressionKind::COMPOSITE_LITERAL: {
                vector<shared_ptr<Expression>> valueExpressions = dynamic_pointer_cast<ExpressionCompositeLiteral>(valueExpression)->getExpressions();
                int sourceCount = valueExpressions.size();
                int targetCount = targetWrappedValue->getArrayType()->getNumElements();
                int count = min(sourceCount, targetCount);
                for (int i=0; i<count; i++) {
                    llvm::Value *index[] = {
                        builder->getInt32(0),
                        builder->getInt32(i)
                    };
                    llvm::Value *targetPointerValue = targetWrappedValue->getPointerValue();
                    llvm::Value *targetPtr = builder->CreateGEP(targetWrappedValue->getType(), targetPointerValue, index, format("gep_data-{}", string(targetPointerValue->getName())));
                    llvm::Value *sourceValue = wrappedValueForExpression(valueExpressions.at(i))->getValue();
                    if (sourceValue == nullptr)
                        return;
                    llvm::StoreInst *store = builder->CreateStore(sourceValue, targetPtr);
                    if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetWrappedValue->getValueType()))
                        store->setVolatile(valueTypePtr->getIsVolatile());
                }
                break;
            }
            // data <- ?
            // copy each value from one allocated array to another allocated array
            case ExpressionKind::VALUE: // data <- data
            case ExpressionKind::CHAINED: // data <- .val
            case ExpressionKind::IF_ELSE: // data <- if else
            case ExpressionKind::CALL: { // data <- function()
                shared_ptr<WrappedValue> sourceWrappedValue;

                if (valueExpression->getKind() == ExpressionKind::VALUE) {
                    shared_ptr<ExpressionValue> expressionValue = dynamic_pointer_cast<ExpressionValue>(valueExpression);
                    sourceWrappedValue = scope->getWrappedValue(expressionValue->getIdentifier());
                } else if (valueExpression->getKind() == ExpressionKind::CALL) {
                    shared_ptr<ExpressionCall> expressionCall = dynamic_pointer_cast<ExpressionCall>(valueExpression);
                    sourceWrappedValue = wrappedValueForExpression(expressionCall);
                } else {
                    shared_ptr<ExpressionChained> expressionChained = dynamic_pointer_cast<ExpressionChained>(valueExpression);
                    sourceWrappedValue = wrappedValueForExpression(expressionChained);
                }
                if (sourceWrappedValue == nullptr)
                    return;

                if (!sourceWrappedValue->isArray()) {
                    markErrorInvalidType(valueExpression->getValueType()->getLocation());
                    return;
                }

                // make sure we don't go over the bounds
                int sourceCount = sourceWrappedValue->getArrayType()->getArrayNumElements();
                int targetCount = targetWrappedValue->getArrayType()->getNumElements();
                int elementsCount = min(sourceCount, targetCount);
                int elementSize = sizeInBitsForType(sourceWrappedValue->getArrayType()->getElementType()) / 8;

                builder->CreateMemCpy(
                    targetWrappedValue->getPointerValue(),
                    llvm::MaybeAlign(1),
                    sourceWrappedValue->getPointerValue(),
                    llvm::MaybeAlign(1),
                    elementsCount * elementSize
                );
                break;
            }
            default: {
                markErrorInvalidAssignment(valueExpression->getLocation());
                return;
            }
        }
    // blob
    } else if (targetWrappedValue->isBlobStruct()) {
        switch (valueExpression->getKind()) {
            // blob <- { }
            case ExpressionKind::COMPOSITE_LITERAL: {
                vector<shared_ptr<Expression>> valueExpressions = dynamic_pointer_cast<ExpressionCompositeLiteral>(valueExpression)->getExpressions();
                int membersCount = targetWrappedValue->getStructType()->getStructNumElements();
                for (int i=0; i<membersCount; i++) {
                    llvm::Value *index[] = {
                        builder->getInt32(0),
                        builder->getInt32(i)
                    };
                    shared_ptr<WrappedValue> wrappedSourceValue = wrappedValueForExpression(valueExpressions.at(i));
                    if (wrappedSourceValue == nullptr) {
                        markErrorInvalidType(valueExpression->getValueType()->getLocation());
                        return;
                    }
                    llvm::Value *targetPointerValue = targetWrappedValue->getPointerValue();
                    llvm::Value *targetMember = builder->CreateGEP(targetWrappedValue->getType(), targetPointerValue, index, format("gep_blob-{}", string(targetPointerValue->getName())));
                    llvm::StoreInst *store = builder->CreateStore(wrappedSourceValue->getValue(), targetMember);
                    if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetWrappedValue->getValueType()))
                        store->setVolatile(valueTypePtr->getIsVolatile());
                }
                break;
            }
            // blob <- ?
            case ExpressionKind::VALUE: // blob <- blob
            case ExpressionKind::CHAINED: // blob <- .val
            case ExpressionKind::IF_ELSE: // blob <- if else
            case ExpressionKind::CALL: { // blob <- function()
                shared_ptr<WrappedValue> sourceWrappedValue = wrappedValueForExpression(valueExpression);
                if (sourceWrappedValue == nullptr)
                    return;
                llvm::Value *sourceValue = sourceWrappedValue->getValue();
                if (sourceValue == nullptr)
                    return;
                llvm::Value *targetValue = targetWrappedValue->getPointerValue();
                if (targetValue == nullptr)
                    return;
                llvm::StoreInst *store = builder->CreateStore(sourceValue, targetValue);
                if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetWrappedValue->getValueType()))
                    store->setVolatile(valueTypePtr->getIsVolatile());
                break;
            }
            default: {
                markErrorInvalidAssignment(valueExpression->getLocation());
                break;
            }
        }
    // enum
    } else if (targetWrappedValue->isEnumStruct()) {
        switch (valueExpression->getKind()) {
            // enum <- { }
            case ExpressionKind::COMPOSITE_LITERAL: {
                vector<shared_ptr<Expression>> valueExpressions = dynamic_pointer_cast<ExpressionCompositeLiteral>(valueExpression)->getExpressions();
                if (valueExpressions.size() > 1) {
                    markErrorInvalidType(valueExpression->getLocation());
                    return;
                }

                // store tag
                shared_ptr<ValueTypeEnumField> valueTypeEnumField = dynamic_pointer_cast<ValueTypeEnumField>(targetWrappedValue->getValueType());
                
                vector<llvm::Constant*> values;
                // enum tag value
                llvm::Constant *tagValue = scope->getEnumFieldTagValue(valueTypeEnumField->getEnumFieldSymbolName()->getGlobalName());
                values.push_back(tagValue);
                // payload value
                llvm::Constant *payloadValue = llvm::Constant::getNullValue(typeBoxed);
                values.push_back(payloadValue);

                llvm::ArrayRef<llvm::Constant *> constantValues = llvm::ArrayRef(values);
                llvm::Constant *constantStructValue = llvm::ConstantStruct::get(typeEnumStruct, constantValues);
                llvm::StoreInst *store = builder->CreateStore(constantStructValue, targetWrappedValue->getPointerValue());
                if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetWrappedValue->getValueType()))
                    store->setVolatile(valueTypePtr->getIsVolatile());

                // store payload
                if (valueExpressions.size() == 1) {
                    llvm::Value *index[] = {
                        builder->getInt32(0),
                        builder->getInt32(1)
                    };
                    shared_ptr<WrappedValue> wrappedSourceValue = wrappedValueForExpression(valueExpressions.at(0));
                    if (wrappedSourceValue == nullptr) {
                        markErrorInvalidType(valueExpression->getValueType()->getLocation());
                        return;
                    }
                    llvm::Value *targetPointerValue = targetWrappedValue->getPointerValue();
                    llvm::Value *targetMember = builder->CreateGEP(targetWrappedValue->getType(), targetPointerValue, index, format("gep_enum-{}", string(targetPointerValue->getName())));
                    llvm::StoreInst *store = builder->CreateStore(wrappedSourceValue->getValue(), targetMember);
                    if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetWrappedValue->getValueType()))
                        store->setVolatile(valueTypePtr->getIsVolatile());
                }
                break;
            }
            // enum <- ?
            case ExpressionKind::VALUE: // enum <- enum
            case ExpressionKind::CHAINED: // enum <- .val
            case ExpressionKind::IF_ELSE: // enum <- if else
            case ExpressionKind::CALL: { // enum <- function()
                shared_ptr<WrappedValue> sourceWrappedValue = wrappedValueForExpression(valueExpression);
                if (sourceWrappedValue == nullptr)
                    return;
                llvm::Value *sourceValue = sourceWrappedValue->getValue();
                if (sourceValue == nullptr)
                    return;
                llvm::Value *targetValue = targetWrappedValue->getPointerValue();
                if (targetValue == nullptr)
                    return;
                llvm::StoreInst *store = builder->CreateStore(sourceValue, targetValue);
                if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetWrappedValue->getValueType()))
                    store->setVolatile(valueTypePtr->getIsVolatile());
                break;
            }
            // enum <- invalid
            default: {
                markErrorInvalidAssignment(valueExpression->getLocation());
                break;
            }
        }
    // proto
    } else if (targetWrappedValue->isProtoStruct()) {
        switch (valueExpression->getKind()) {
            // proto <- { }
            case ExpressionKind::COMPOSITE_LITERAL: {
                vector<shared_ptr<Expression>> valueExpressions = dynamic_pointer_cast<ExpressionCompositeLiteral>(valueExpression)->getExpressions();
                shared_ptr<WrappedValue> sourceWrappedValue = wrappedValueForExpression(valueExpressions.at(0));
                string sourceBlobName = dynamic_pointer_cast<ValueTypeBlob>(dynamic_pointer_cast<ValueTypePtr>(sourceWrappedValue->getValueType())->getPointeeValueType())->getSymbolName()->getGlobalName();
                llvm::StructType *sourceStructType = scope->getStructType(sourceBlobName);
                llvm::Value *sourcePointerValue = sourceWrappedValue->getValue();
                if (sourcePointerValue == nullptr)
                    return;

                string targetProtoName = dynamic_pointer_cast<ValueTypeProto>(targetWrappedValue->getValueType())->getSymbolName()->getGlobalName();
                auto targetProtoMembers = *scope->getProtoStructMembers(targetProtoName);

                int targetMembersCount = targetWrappedValue->getStructType()->getStructNumElements();
                for (int i=0; i<targetMembersCount; i++) {
                    llvm::Value *sourceValue;
                    if (i == 0) {
                        // first index should be pointer to the implementing blob
                        sourceValue = sourcePointerValue;
                    } else {
                        pair<string, shared_ptr<ValueType>> targetMember = targetProtoMembers.at(i - 1);
                        // if subsequent member is a function, retrieve function from the registered ones
                        if (dynamic_pointer_cast<ValueTypePtr>(targetMember.second)->getPointeeValueType()->isFun()) {
                            string sourceFunctionName = format("{}.{}", sourceBlobName, targetMember.first);
                            sourceValue = scope->getFunction(sourceFunctionName);
                        // otherwise figure out index and copy value from the source struct
                        } else {
                            int sourceMemberIndex = *scope->getStructMemberIndex(sourceBlobName, targetMember.first);
                            llvm::Value *sourceIndex[] = {
                                builder->getInt32(0),
                                builder->getInt32(sourceMemberIndex)
                            };
                            sourceValue = builder->CreateGEP(sourceStructType, sourcePointerValue, sourceIndex);
                        }
                    }

                    llvm::Value *targetIndex[] = {
                        builder->getInt32(0),
                        builder->getInt32(i)
                    };
                    llvm::StructType *targetStructType = targetWrappedValue->getStructType();
                    llvm::Value *targetMember = builder->CreateGEP(targetStructType, targetWrappedValue->getPointerValue(), targetIndex);
                    llvm::StoreInst *store = builder->CreateStore(sourceValue, targetMember);
                    if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetWrappedValue->getValueType()))
                        store->setVolatile(valueTypePtr->getIsVolatile());
                }
                break;
            }
            // proto <- ?
            case ExpressionKind::VALUE: // proto <- proto
            case ExpressionKind::CHAINED: // proto <- .val
            case ExpressionKind::IF_ELSE: // proto <- if else
            case ExpressionKind::CALL: { // proto <- function()
                shared_ptr<WrappedValue> sourceWrappedValue = wrappedValueForExpression(valueExpression);
                if (sourceWrappedValue == nullptr)
                    return;
                llvm::Value *sourceValue = sourceWrappedValue->getValue();
                if (sourceValue == nullptr)
                    return;
                llvm::Value *targetValue = targetWrappedValue->getPointerValue();
                if (targetValue == nullptr)
                    return;
                llvm::StoreInst *store = builder->CreateStore(sourceValue, targetValue);
                if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetWrappedValue->getValueType()))
                    store->setVolatile(valueTypePtr->getIsVolatile());
                break;
            }
            default: {
                markErrorInvalidAssignment(valueExpression->getLocation());
                break;
            }
        }
    // ptr
    } else if (targetWrappedValue->getValueType()->getKind() == ValueTypeKind::PTR) {
        switch (valueExpression->getKind()) {
            // ptr <- { }
            case ExpressionKind::COMPOSITE_LITERAL: {
                vector<shared_ptr<Expression>> valueExpressions = dynamic_pointer_cast<ExpressionCompositeLiteral>(valueExpression)->getExpressions();
                if (valueExpressions.size() != 1) {
                    markErrorInvalidAssignment(valueExpression->getLocation());
                    break;
                }
                shared_ptr<WrappedValue> adrWrappedValue = wrappedValueForExpression(valueExpressions.at(0));
                if (adrWrappedValue == nullptr)
                    break;

                llvm::Value *sourceValue = adrWrappedValue->getValue();
                llvm::Value *targetValue = targetWrappedValue->getPointerValue();
                llvm::StoreInst *store = builder->CreateStore(sourceValue, targetValue);
                if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetWrappedValue->getValueType()))
                    store->setVolatile(valueTypePtr->getIsVolatile());
                break;
            }
            // ptr <- ?
            case ExpressionKind::VALUE: // ptr <- ptr
            case ExpressionKind::CHAINED: // ptr <- .val
            case ExpressionKind::IF_ELSE: // ptr <- if else
            case ExpressionKind::CALL: { // ptr <- function()
                shared_ptr<WrappedValue> wrappedSourceValue = wrappedValueForExpression(valueExpression);
                if (wrappedSourceValue == nullptr) {
                    markErrorInvalidAssignment(valueExpression->getLocation());
                    return;
                }
                llvm::StoreInst *store = builder->CreateStore(wrappedSourceValue->getValue(), targetWrappedValue->getPointerValue());
                if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(wrappedSourceValue->getValueType()))
                    store->setVolatile(valueTypePtr->getIsVolatile());
                break;
            }
            default: {
                markErrorInvalidAssignment(valueExpression->getLocation());
                break;
            }
        }
    // bit
    } else if (targetWrappedValue->isBit()) {
        llvm::Value *bitAccessValue = targetWrappedValue->getBitAccessValue();
        llvm::Value *bitIndexValue = targetWrappedValue->getBitIndexValue();
        if (bitAccessValue == nullptr || bitIndexValue == nullptr) {
            markErrorInvalidBuiltIn(valueExpression->getLocation(), "bit");
            return;
        }

        // Convert index into bitmask with the same bit-width as the source bit access value
        llvm::Value *constantOne = llvm::ConstantInt::get(typeI64, 1);
        bitIndexValue = builder->CreateZExt(bitIndexValue, typeI64);
        llvm::Value *maskValue = builder->CreateShl(constantOne, bitIndexValue, "", false, false);
        maskValue = builder->CreateTruncOrBitCast(maskValue, bitAccessValue->getType());

        // Check if we set or unset a bit
        std::shared_ptr<WrappedValue> sourceWrappedValue = wrappedValueForExpression(valueExpression);
        if (sourceWrappedValue == nullptr)
            return;
        // The source value can only be a bool
        if (!sourceWrappedValue->getValueType()->isBool()) {
            markErrorInvalidType(valueExpression->getLocation());
            return;
        }
        llvm::Value *sourceValue = sourceWrappedValue->getValue();
        if (sourceValue == nullptr)
            return;

        // Create set/unset block
        llvm::Function *fun = builder->GetInsertBlock()->getParent();

        llvm::BasicBlock *setBlock = llvm::BasicBlock::Create(*context, "setBlock");
        llvm::BasicBlock *unsetBlock = llvm::BasicBlock::Create(*context, "unsetBlock");
        llvm::BasicBlock *mergeBlock = llvm::BasicBlock::Create(*context, "mergeBlock");

        builder->CreateCondBr(sourceValue, setBlock, unsetBlock);

        // Set block
        fun->insert(fun->end(), setBlock);
        builder->SetInsertPoint(setBlock);

        llvm::Value *setValue = builder->CreateOr(bitAccessValue, maskValue);
        builder->CreateStore(setValue, targetWrappedValue->getPointerValue());

        builder->CreateBr(mergeBlock);

        // Unset block
        fun->insert(fun->end(), unsetBlock);
        builder->SetInsertPoint(unsetBlock);

        maskValue = builder->CreateNot(maskValue);
        llvm::Value *unsetValue = builder->CreateAnd(bitAccessValue, maskValue);
        builder->CreateStore(unsetValue, targetWrappedValue->getPointerValue());

        builder->CreateBr(mergeBlock);

        // Merge block
        fun->insert(fun->end(), mergeBlock);
        builder->SetInsertPoint(mergeBlock);
    // simple
    } else {
        switch (valueExpression->getKind()) {
            case ExpressionKind::BINARY: // simple <- binary expression
            case ExpressionKind::CALL: // simple <- function()
            case ExpressionKind::CHAINED: // simple <- .val
            case ExpressionKind::GROUPING: // simple <- ( expression )
            case ExpressionKind::IF_ELSE: // simple <- if else
            case ExpressionKind::LITERAL: // simple <- literal
            case ExpressionKind::MATCH:
            case ExpressionKind::UNARY: // simple <- unary expression
            case ExpressionKind::VALUE: { // simple <- var
                shared_ptr<WrappedValue> sourceWrappedValue = wrappedValueForExpression(valueExpression);
                if (sourceWrappedValue == nullptr)
                    return;
                llvm::Value *sourceValue = sourceWrappedValue->getValue();
                if (sourceValue == nullptr)
                    return;
                llvm::Value *targetValue = targetWrappedValue->getPointerValue();
                if (targetValue == nullptr)
                    return;
                llvm::StoreInst *store = builder->CreateStore(sourceValue, targetValue);
                if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetWrappedValue->getValueType()))
                    store->setVolatile(valueTypePtr->getIsVolatile());
                break;
            }
            default: {
                markErrorInvalidAssignment(valueExpression->getLocation());
                return;
            }
        }
    }
}

llvm::AllocaInst *ModuleBuilder::buildAlloca(llvm::Type *type, const string &identifier) {
    llvm::BasicBlock *currentInsertPoint = builder->GetInsertBlock();

    if (this->currentInitBlock != nullptr)
        builder->SetInsertPoint(this->currentInitBlock);

    llvm::AllocaInst *alloca = builder->CreateAlloca(type, nullptr, identifier);

    if (this->currentInitBlock != nullptr)
        builder->SetInsertPoint(currentInsertPoint);

    return alloca;
}


// Expressions

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<Expression> expression) {
    if (expression == nullptr)
        return nullptr;

    switch (expression->getKind()) {
        case ExpressionKind::BINARY:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionBinary>(expression));
        case ExpressionKind::BLOCK:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionBlock>(expression));
        case ExpressionKind::CALL:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionCall>(expression));
        // Cast ?
        case ExpressionKind::CHAINED:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionChained>(expression));
        case ExpressionKind::COMPOSITE_LITERAL:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionCompositeLiteral>(expression));
        case ExpressionKind::GROUPING:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionGrouping>(expression));
        case ExpressionKind::IF_ELSE:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionIfElse>(expression));
        case ExpressionKind::LITERAL:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionLiteral>(expression));
        case ExpressionKind::MATCH:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionMatch>(expression));
        case ExpressionKind::NONE:
            return WrappedValue::wrappedNone(typeVoid, ValueTypeSimple::NONE);
        case ExpressionKind::UNARY:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionUnary>(expression));
        case ExpressionKind::VALUE:
            return wrappedValueForExpression(dynamic_pointer_cast<ExpressionValue>(expression));
        default:
            break;
    }

    markErrorUnexpected(expression->getLocation(), "expression");
    return nullptr;
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionBinary> expressionBinary) {
    // Local logical AND & OR need spearate path for short circuiting
    bool isLocal = builder->GetInsertBlock() != nullptr;
    bool isAnd = expressionBinary->getOperation() == ExpressionBinaryOperation::AND;
    bool isOr = expressionBinary->getOperation() == ExpressionBinaryOperation::OR;
    if (isLocal && (isAnd || isOr)) {
            llvm::Function *fun = builder->GetInsertBlock()->getParent();

            llvm::BasicBlock *leftBlock;
            llvm::BasicBlock *rightBlock = llvm::BasicBlock::Create(*context, "andRightBlock");
            llvm::BasicBlock *mergeBlock = llvm::BasicBlock::Create(*context, "andMergeBlock");

            // Left
            shared_ptr<WrappedValue> leftWrappedValue = wrappedValueForExpression(expressionBinary->getLeft());
            if (leftWrappedValue == nullptr)
                return nullptr;
            llvm::Value *leftValue = leftWrappedValue->getValue();
            leftBlock = builder->GetInsertBlock();
            if (leftValue == nullptr)
                return nullptr;

            if (isAnd) {
                builder->CreateCondBr(leftValue, rightBlock, mergeBlock);
            } else {
                builder->CreateCondBr(leftValue, mergeBlock, rightBlock);
            }

            // Right
            fun->insert(fun->end(), rightBlock);
            builder->SetInsertPoint(rightBlock);
            shared_ptr<WrappedValue> rightWrappedValue = wrappedValueForExpression(expressionBinary->getRight());
            if (rightWrappedValue == nullptr)
                return nullptr;
            llvm::Value *rightValue = rightWrappedValue->getValue();
            if (rightValue == nullptr)
                return nullptr;
            builder->CreateBr(mergeBlock);
            rightBlock = builder->GetInsertBlock();

            // Merge
            fun->insert(fun->end(), mergeBlock);
            builder->SetInsertPoint(mergeBlock);

            // Phi
            llvm::PHINode *phi = builder->CreatePHI(typeBool, 2, "andResult");
            if (isAnd) {
                phi->addIncoming(builder->getFalse(), leftBlock);
            } else {
                phi->addIncoming(builder->getTrue(), leftBlock);
            }
            phi->addIncoming(rightValue, rightBlock);

            return WrappedValue::wrappedValue(phi, expressionBinary->getValueType());
    }

    // For all the other operations
    shared_ptr<WrappedValue> leftWrappedValue = wrappedValueForExpression(expressionBinary->getLeft());
    shared_ptr<WrappedValue> rightWrappedValue = wrappedValueForExpression(expressionBinary->getRight());
    if (leftWrappedValue == nullptr || rightWrappedValue == nullptr)
        return nullptr;

    llvm::Value *leftValue = leftWrappedValue->getValue();
    llvm::Value *rightValue = rightWrappedValue->getValue();
    if (leftValue == nullptr || rightValue == nullptr)
        return nullptr;

    // First prepare extracted values if necessary
    int leftSize = sizeInBitsForType(leftValue->getType());
    int rightSize = sizeInBitsForType(rightValue->getType());

    // Figure out what types and sizes we should operate on
    llvm::Type *widenType = llvmTypeForValueType(expressionBinary->getValueType());
    int widenSize = sizeInBitsForType(widenType);
    if (leftSize > widenSize) {
        widenSize = leftSize;
        widenType = leftValue->getType();
    } else if (rightSize > widenSize) {
        widenSize = rightSize;
        widenType = rightValue->getType();
    }

    // Bit test needs a special consideration because it's multiple operations
    if (expressionBinary->getOperation() == ExpressionBinaryOperation::BIT_TEST) {
        if (leftSize > rightSize) {
            widenSize = leftSize;
            widenType = leftValue->getType();
        } else {
            widenSize = rightSize;
            widenType = rightValue->getType();
        }
    }

    // Convert pointers to int for pointer arithmetic
    if (leftValue->getType()->isPointerTy()) {
        leftValue = builder->CreatePtrToInt(leftValue, typePtrInt);
    // Widden integers
    } else if (leftSize < widenSize) {
        if (leftWrappedValue->getValueType()->isSignedInteger()) {
            leftValue = builder->CreateSExt(leftValue, widenType);
        } else {
            leftValue = builder->CreateZExt(leftValue, widenType);
        }
    // For enums, extract values
    } else if (leftWrappedValue->isEnumStruct()) {
        leftValue = builder->CreateExtractValue(leftValue, {0});
    }

    // Convert pointers to int for pointer arithmetic
    if (rightValue->getType()->isPointerTy()) {
        rightValue = builder->CreatePtrToInt(rightValue, typePtrInt);
    // Widden integers
    } else if (rightSize < widenSize) {
        if (!expressionBinary->isBitwise() && rightWrappedValue->getValueType()->isSignedInteger()) {
            rightValue = builder->CreateSExt(rightValue, widenType);
        } else {
            rightValue = builder->CreateZExt(rightValue, widenType);
        }
    // For enums, extract values
    } else if (rightWrappedValue->isEnumStruct()) {
        rightValue = builder->CreateExtractValue(rightValue, {0});
    }

    // types will match in cases when it's important
    shared_ptr<ValueType> valueType = expressionBinary->getLeft()->getValueType();

    llvm::Value *resultValue = nullptr;
    switch (expressionBinary->getOperation()) {
        // logical
        case ExpressionBinaryOperation::OR: {
            resultValue = builder->CreateLogicalOr(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::XOR: {
            resultValue = builder->CreateXor(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::AND: {
            resultValue = builder->CreateLogicalAnd(leftValue, rightValue);
            break;
        }

        // bitwise
        case ExpressionBinaryOperation::BIT_TEST: {
            // value & test = test
            llvm::Value *andResultValue = builder->CreateAnd(leftValue, rightValue);
            llvm::Value *compareResultValue = builder->CreateICmpEQ(andResultValue, rightValue);
            resultValue = builder->CreateSelect(
                compareResultValue,
                llvm::ConstantInt::getBool(typeBool, true),
                llvm::ConstantInt::getBool(typeBool, false)
            );
            break;
        }
        case ExpressionBinaryOperation::BIT_OR: {
            resultValue = builder->CreateOr(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::BIT_XOR: {
            resultValue = builder->CreateXor(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::BIT_AND: {
            resultValue = builder->CreateAnd(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::BIT_SHL: {
            resultValue = builder->CreateShl(leftValue, rightValue, "", false, false);
            break;
        }
        case ExpressionBinaryOperation::BIT_SHR: {
            if (valueType->isSignedInteger()) {
                resultValue = builder->CreateAShr(leftValue, rightValue);
            } else {
                resultValue = builder->CreateLShr(leftValue, rightValue);
            }
            break;
        }

        // comparison
        case ExpressionBinaryOperation::EQUAL: {
            // data = data
            if (valueType->isData()) {
                llvm::Value *leftVectorValue = toVector(leftValue);
                llvm::Value *rightVectorValue = toVector(rightValue);

                // Make sure that the vectors are of identical size
                llvm::ElementCount leftCount = llvm::dyn_cast<llvm::VectorType>(leftVectorValue->getType())->getElementCount();
                llvm::ElementCount rightCount = llvm::dyn_cast<llvm::VectorType>(rightVectorValue->getType())->getElementCount();
                if (!leftCount.isFixed() || !rightCount.isFixed() || leftCount.getFixedValue() != rightCount.getFixedValue()) {
                    markErrorInvalidOperationBinary(
                        expressionBinary->getLocation(),
                        expressionBinary->getOperation(),
                        expressionBinary->getLeft()->getValueType(),
                        expressionBinary->getRight()->getValueType()
                    );
                    return nullptr;
                }

                if (valueType->toData()->getElementValueType()->isFloat()) {
                    resultValue = builder->CreateFCmpOEQ(leftVectorValue, rightVectorValue);
                } else {
                    resultValue = builder->CreateICmpEQ(leftVectorValue, rightVectorValue); 
                }
                resultValue = builder->CreateAndReduce(resultValue);
            // float = float
            } else if (valueType->isFloat()) {
                resultValue = builder->CreateFCmpOEQ(leftValue, rightValue);
            // int = int
            } else if (valueType->isInteger() || valueType->isBool() || valueType->isEnum()) {
                resultValue = builder->CreateICmpEQ(leftValue, rightValue);
            }

            break;
        }
        case ExpressionBinaryOperation::NOT_EQUAL: {
            // data != data
            if (valueType->isData()) {
                llvm::Value *leftVectorValue = toVector(leftValue);
                llvm::Value *rightVectorValue = toVector(rightValue);

                // Make sure that the vectors are of identical size
                llvm::ElementCount leftCount = llvm::dyn_cast<llvm::VectorType>(leftVectorValue->getType())->getElementCount();
                llvm::ElementCount rightCount = llvm::dyn_cast<llvm::VectorType>(rightVectorValue->getType())->getElementCount();
                if (!leftCount.isFixed() || !rightCount.isFixed() || leftCount.getFixedValue() != rightCount.getFixedValue()) {
                    markErrorInvalidOperationBinary(
                        expressionBinary->getLocation(),
                        expressionBinary->getOperation(),
                        expressionBinary->getLeft()->getValueType(),
                        expressionBinary->getRight()->getValueType()
                    );
                    return nullptr;
                }

                if (valueType->toData()->getElementValueType()->isFloat()) {
                    resultValue = builder->CreateFCmpONE(leftVectorValue, rightVectorValue);
                } else {
                    resultValue = builder->CreateICmpNE(leftVectorValue, rightVectorValue);
                }
                resultValue = builder->CreateAndReduce(resultValue);
            // float != float
            } else if (valueType->isFloat()) {
                resultValue = builder->CreateFCmpONE(leftValue, rightValue);
            // int != int
            } else {
                resultValue = builder->CreateICmpNE(leftValue, rightValue);
            }
            
            break;
        }
        case ExpressionBinaryOperation::LESS: {
            if (valueType->isUnsignedInteger())
                resultValue = builder->CreateICmpULT(leftValue, rightValue);
            else if (valueType->isSignedInteger())
                resultValue = builder->CreateICmpSLT(leftValue, rightValue);
            else if(valueType->isFloat())
                resultValue = builder->CreateFCmpOLT(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::LESS_EQUAL: {
            if (valueType->isUnsignedInteger())
                resultValue = builder->CreateICmpULE(leftValue, rightValue);
            else if (valueType->isSignedInteger())
                resultValue = builder->CreateICmpSLE(leftValue, rightValue);
            else if(valueType->isFloat())
                resultValue = builder->CreateFCmpOLE(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::GREATER: {
            if (valueType->isUnsignedInteger())
                resultValue = builder->CreateICmpUGT(leftValue, rightValue);
            else if (valueType->isSignedInteger())
                resultValue = builder->CreateICmpSGT(leftValue, rightValue);
            else if(valueType->isFloat())
                resultValue = builder->CreateFCmpOGT(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::GREATER_EQUAL: {
            if (valueType->isUnsignedInteger())
                resultValue = builder->CreateICmpUGE(leftValue, rightValue);
            else if (valueType->isSignedInteger())
                resultValue = builder->CreateICmpSGE(leftValue, rightValue);
            else if(valueType->isFloat())
                resultValue = builder->CreateFCmpOGE(leftValue, rightValue);
            break;
        }

        // mathematical
        case ExpressionBinaryOperation::ADD: {
            if (valueType->isInteger())
                resultValue = builder->CreateAdd(leftValue, rightValue);
            else if (valueType->isFloat())
                resultValue = builder->CreateFAdd(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::SUB: {
            if (valueType->isInteger())
                resultValue = builder->CreateSub(leftValue, rightValue);
            else if (valueType->isFloat())
                resultValue = builder->CreateFSub(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::MUL: {
            if (valueType->isInteger())
                resultValue = builder->CreateMul(leftValue, rightValue);
            else if (valueType->isFloat())
                resultValue = builder->CreateFMul(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::DIV: {
            if (valueType->isUnsignedInteger())
                resultValue = builder->CreateUDiv(leftValue, rightValue);
            else if (valueType->isSignedInteger())
                resultValue = builder->CreateSDiv(leftValue, rightValue);
            else if (valueType->isFloat())
                resultValue = builder->CreateFDiv(leftValue, rightValue);
            break;
        }
        case ExpressionBinaryOperation::MOD: {
            if (valueType->isUnsignedInteger())
                resultValue = builder->CreateURem(leftValue, rightValue);
            else if (valueType->isSignedInteger())
                resultValue = builder->CreateSRem(leftValue, rightValue);
            else if (valueType->isFloat())
                resultValue = builder->CreateFRem(leftValue, rightValue);
            break;
        }
    }

    if (resultValue == nullptr) {
        markErrorInvalidOperationBinary(
            expressionBinary->getLocation(),
            expressionBinary->getOperation(),
            expressionBinary->getLeft()->getValueType(),
            expressionBinary->getRight()->getValueType()
        );
        return nullptr;  
    }

    // convert back int to ptr if we did pointer arithmetic
    if (expressionBinary->getValueType()->isAddress())
        resultValue = builder->CreateIntToPtr(resultValue, typePtr);

    return WrappedValue::wrappedValue(resultValue, expressionBinary->getValueType());
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionBlock> expressionBlock) {
    buildStatement(expressionBlock->getStatementBlock());
    return wrappedValueForExpression(expressionBlock->getResultStatementExpression()->getExpression());
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionCall> expressionCall) {
    if (llvm::Function *fun = scope->getFunction(expressionCall->getGlobalName())) {
        return wrappedValueForCall(fun, fun->getFunctionType(), {}, expressionCall->getArgumentExpressions(), expressionCall->getValueType());
    }

    if (llvm::InlineAsm *rawFun = scope->getInlineAsm(expressionCall->getGlobalName())) {
        vector<llvm::Value *>argValues;
        for (shared_ptr<Expression> &argumentExpression : expressionCall->getArgumentExpressions()) {
            llvm::Value *argValue = wrappedValueForExpression(argumentExpression)->getValue();
            argValues.push_back(argValue);
        }
        llvm::CallInst *resultValue = builder->CreateCall(rawFun, llvm::ArrayRef(argValues));
        return WrappedValue::wrappedValue(resultValue, expressionCall->getValueType());
    }

    markErrorNotDefined(expressionCall->getLocation(), format("function \"{}\"", expressionCall->getGlobalName()));
    return nullptr;
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionChained> expressionChained) {
    shared_ptr<WrappedValue> currentWrappedValue;
    shared_ptr<Expression> parentExpression;

    vector<shared_ptr<Expression>> chainExpressions = expressionChained->getChainExpressions();
    for (int i=0; i<chainExpressions.size(); i++) {
        shared_ptr<Expression> chainExpression = chainExpressions.at(i);

        // If the first expression is a cast, try doing a built-in on a type
        if (currentWrappedValue == nullptr && chainExpression->getKind() == ExpressionKind::CAST && chainExpressions.size() >= 2) {
            llvm::Type *type = llvmTypeForValueType(chainExpression->getValueType());
            shared_ptr<ExpressionValue> childExpressionValue = dynamic_pointer_cast<ExpressionValue>(chainExpressions.at(++i));
            if (childExpressionValue == nullptr) {
                markErrorInvalidCast(chainExpression->getLocation());
                return nullptr;
            }
            currentWrappedValue = wrappedValueForTypeBuiltIn(type, childExpressionValue);
            parentExpression = chainExpression;
        // If first in chain is a composite, then next should be a cast
        } else if (
            currentWrappedValue == nullptr &&
            chainExpressions.size() >= 2 &&
            chainExpression->getKind() == ExpressionKind::COMPOSITE_LITERAL &&
            chainExpressions.at(i+1)->getKind() == ExpressionKind::CAST
        ) {
            shared_ptr<ExpressionCompositeLiteral> expressionCompositeLiteral = dynamic_pointer_cast<ExpressionCompositeLiteral>(chainExpression);
            shared_ptr<ExpressionCast> expressionCast = dynamic_pointer_cast<ExpressionCast>(chainExpressions.at(i+1));

            // create an anonymous variable
            llvm::Type *type = llvmTypeForValueType(expressionCast->getValueType(), false);
            llvm::AllocaInst *alloca = buildAlloca(type, format("ch_{}", i));
            shared_ptr<WrappedValue> wrappedValue = WrappedValue::wrappedValue(alloca, expressionCast->getValueType());
            buildAssignment(wrappedValue, expressionCompositeLiteral);
            currentWrappedValue = wrappedValue;
            parentExpression = expressionCast;

            // skip one chain
            i++;
        // Otherwise first in chain is treated as a single variable
        } else if (currentWrappedValue == nullptr) {
            currentWrappedValue = wrappedValueForExpression(chainExpression);
            parentExpression = chainExpression;
            if (currentWrappedValue == nullptr)
                return nullptr;
        // Cast expression?
        } else if (shared_ptr<ExpressionCast> expressionCast = dynamic_pointer_cast<ExpressionCast>(chainExpression)) {
            currentWrappedValue = wrappedValueForCast(currentWrappedValue, expressionCast->getValueType(), expressionCast->getShouldClamp());
            parentExpression = chainExpression;
            if (currentWrappedValue == nullptr)
                return nullptr;
        // Built-in expression?
        } else if(shared_ptr<WrappedValue> builtInValue = wrappedValueForBuiltIn(currentWrappedValue, parentExpression, chainExpression)) {
            currentWrappedValue = builtInValue;
            parentExpression = chainExpression;
        // Blob expression?
        } else if (parentExpression->getValueType()->isBlob()) {
            string parentBlobName = dynamic_pointer_cast<ValueTypeBlob>(parentExpression->getValueType())->getSymbolName()->getGlobalName();

            // call expression?
            if (shared_ptr<ExpressionCall> expressionCall = dynamic_pointer_cast<ExpressionCall>(chainExpression)) {
                string functionName = format("{}.{}", parentBlobName, expressionCall->getName());
                llvm::Function *fun = scope->getFunction(functionName);
                if (fun == nullptr) {
                    markErrorNotDefined(expressionCall->getLocation(), format("function \"{}\"", expressionCall->getName()));
                    return nullptr;
                }
                currentWrappedValue = wrappedValueForCall(
                    fun,
                    fun->getFunctionType(),
                    {currentWrappedValue->getPointerValue()},
                    expressionCall->getArgumentExpressions(),
                    expressionCall->getValueType()
                );
                parentExpression = chainExpression;
            // value expression ?
            } else if (shared_ptr<ExpressionValue> expressionValue = dynamic_pointer_cast<ExpressionValue>(chainExpression)) {
                llvm::Value *sourceValue = nullptr;
                llvm::Value *sourcePointerValue = nullptr;
                llvm::Type *sourceType = nullptr;

                // try member variable
                if (optional<int> memberIndex = scope->getStructMemberIndex(parentBlobName, expressionValue->getIdentifier())) {
                    llvm::Value *index[] = {
                        builder->getInt32(0),
                        builder->getInt32(*memberIndex)
                    };

                    llvm::Type *sourceStructType = currentWrappedValue->getStructType();
                    llvm::Value *sourceStructValue = currentWrappedValue->getPointerValue();
                    llvm::Value *memberPtr = builder->CreateGEP(sourceStructType, sourceStructValue, index, format("gep_blob-{}", string(sourceStructValue->getName())));

                    sourceType = currentWrappedValue->getStructType()->getElementType(*memberIndex);
                    sourceValue = nullptr;
                    sourcePointerValue = memberPtr;
                // try member function
                } else {
                    string functionName = format("{}.{}", parentBlobName, expressionValue->getIdentifier());
                    if (llvm::Function *fun = scope->getFunction(functionName)) {
                        sourceValue = fun;
                        sourcePointerValue = nullptr;
                        sourceType = fun->getType();
                    }
                }

                if ((sourceValue == nullptr && sourcePointerValue == nullptr) || sourceType == nullptr) {
                    markErrorInvalidMember(expressionValue->getLocation(), parentBlobName, expressionValue->getIdentifier());
                    return nullptr;   
                }

                currentWrappedValue = wrappedValueForValue(sourceValue, sourcePointerValue, sourceType, expressionValue);
                parentExpression = chainExpression;
            } else {
                markErrorInvalidType(expressionValue->getValueType()->getLocation());
                return nullptr;
            }
        // Proto expression?
        } else if (parentExpression->getValueType()->isProto()) {
            string parentProtoName = dynamic_pointer_cast<ValueTypeProto>(parentExpression->getValueType())->getSymbolName()->getGlobalName();

            // call expression?
            if (shared_ptr<ExpressionCall> expressionCall = dynamic_pointer_cast<ExpressionCall>(chainExpression)) {
                auto members = *scope->getProtoStructMembers(parentProtoName);
                for (int i=0; i<members.size(); i++) {
                    pair<string, shared_ptr<ValueType>> member = members.at(i);
                    if (expressionCall->getName() == member.first) {
                        llvm::StructType *structType = scope->getProtoStructType(parentProtoName);

                        shared_ptr<ValueType> funValueType = dynamic_pointer_cast<ValueTypePtr>(member.second)->getPointeeValueType();
                        llvm::Type *type = llvmTypeForValueType(funValueType);
                        llvm::FunctionType *funType = llvm::dyn_cast<llvm::FunctionType>(type);

                        // fun value
                        llvm::Value *funIndexMember[] = {
                            builder->getInt32(0),
                            builder->getInt32(i+1)
                        };
                        llvm::Value *funMemberPtr = builder->CreateGEP(structType, currentWrappedValue->getPointerValue(), funIndexMember);
                        llvm::LoadInst *funPointerLoad = builder->CreateLoad(typePtr, funMemberPtr);
                        if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(currentWrappedValue->getValueType()))
                            funPointerLoad->setVolatile(valueTypePtr->getIsVolatile());

                        // it value
                        llvm::Value *itIndexMember[] = {
                            builder->getInt32(0),
                            builder->getInt32(0)
                        };

                        llvm::Value *sourcePointer = currentWrappedValue->getPointerValue();
                        llvm::Value *protoMemberPointer = builder->CreateGEP(structType, sourcePointer, itIndexMember, format("gep_proto-{}", string(sourcePointer->getName())));
                        llvm::LoadInst *blobMemberLoad = builder->CreateLoad(typePtr, protoMemberPointer, format("ld_proto-{}", string(protoMemberPointer->getName())));
                        if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(currentWrappedValue->getValueType()))
                            blobMemberLoad->setVolatile(valueTypePtr->getIsVolatile());

                        currentWrappedValue = wrappedValueForCall(
                            funPointerLoad,
                            funType,
                            {blobMemberLoad},
                            expressionCall->getArgumentExpressions(),
                            expressionCall->getValueType()
                        );
                        parentExpression = chainExpression;
                    }
                }
            // value expression ?
            } else if (shared_ptr<ExpressionValue> expressionValue = dynamic_pointer_cast<ExpressionValue>(chainExpression)) {
                auto members = *scope->getProtoStructMembers(parentProtoName);
                for (int i=0; i<members.size(); i++) {
                    pair<string, shared_ptr<ValueType>> member = members.at(i);
                    if (expressionValue->getIdentifier() == member.first) {
                        llvm::Value *index[] = {
                            builder->getInt32(0),
                            builder->getInt32(i+1)
                        };
                        // function type has to be treated as a pointer (we cannot load a function)
                        llvm::Type *pointeeType = typePtr;
                        if (!dynamic_pointer_cast<ValueTypePtr>(member.second)->getPointeeValueType()->isFun())
                            pointeeType = llvmTypeForValueType(dynamic_pointer_cast<ValueTypePtr>(member.second)->getPointeeValueType());

                        llvm::Value *sourcePointer = currentWrappedValue->getPointerValue();
                        llvm::Value *protoMemberPointer = builder->CreateGEP(currentWrappedValue->getStructType(), sourcePointer, index, format("gep-proto-{}", string(sourcePointer->getName())));
                        llvm::LoadInst *blobMemberLoad = builder->CreateLoad(typePtr, protoMemberPointer, format("ld_proto-{}", string(protoMemberPointer->getName())));
                        if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(currentWrappedValue->getValueType()))
                            blobMemberLoad->setVolatile(valueTypePtr->getIsVolatile());

                        currentWrappedValue = wrappedValueForValue(nullptr, blobMemberLoad, pointeeType, expressionValue);
                        parentExpression = chainExpression;
                    }
                }
            } else {
                markErrorInvalidType(chainExpression->getLocation());
                return nullptr;
            }
        } else {
            markErrorInvalidType(parentExpression->getLocation());
            return nullptr;
        }
    }

    return currentWrappedValue;
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionCompositeLiteral> expressionCompositeLiteral) {
    llvm::Type *type = llvmTypeForValueType(expressionCompositeLiteral->getValueType(), false);
    if (type == nullptr)
        return nullptr;

    // First try making them constant
    if (expressionCompositeLiteral->getValueType()->isData()) {
        vector<llvm::Constant*> constantValues;
        // Try getting count from the count expression if it's a literal
        int elementsCount = 0;
        if (shared_ptr<Expression> countExpression = expressionCompositeLiteral->getValueType()->toData()->getCountExpression()) {
            shared_ptr<WrappedValue> countWrappedValue = wrappedValueForExpression(countExpression);
            if (countWrappedValue == nullptr)
                return nullptr;
            optional<int> oElementesCount = countWrappedValue->getConstantInt();
            if (!oElementesCount)
                return nullptr;
            elementsCount = *oElementesCount;
        }

        for (int i=0; i<elementsCount; i++) {
            shared_ptr<Expression> elementExpression = expressionCompositeLiteral->getExpressions().at(i);
            llvm::Value *value = wrappedValueForExpression(elementExpression)->getValue();
            llvm::Constant *constantValue = llvm::dyn_cast<llvm::Constant>(value);
            if (constantValue == nullptr)
                goto not_constant;
            constantValues.push_back(constantValue);
        }
        llvm::ArrayType *arrayType = llvm::dyn_cast<llvm::ArrayType>(type);
        llvm::Constant *constantArray = llvm::ConstantArray::get(arrayType, constantValues);
        return WrappedValue::wrappedValue(constantArray, expressionCompositeLiteral->getValueType());
    } else if (expressionCompositeLiteral->getValueType()->isBlob()) {
        vector<llvm::Constant*> constantValues;
        for (shared_ptr<Expression> memberExpression : expressionCompositeLiteral->getExpressions()) {
            llvm::Value *value = wrappedValueForExpression(memberExpression)->getValue();
            llvm::Constant *constantValue = llvm::dyn_cast<llvm::Constant>(value);
            if (constantValue == nullptr)
                goto not_constant;
            constantValues.push_back(constantValue);
        }
        llvm::StructType *structType = llvm::dyn_cast<llvm::StructType>(type);
        llvm::Constant *constantStruct = llvm::ConstantStruct::get(structType, constantValues);
        return WrappedValue::wrappedValue(constantStruct, expressionCompositeLiteral->getValueType());
    } else if (expressionCompositeLiteral->getValueType()->isPtr()) {
        return wrappedValueForExpression(expressionCompositeLiteral->getExpressions().at(0));
    }

    // Otherwise try normal dynamic alloca
    not_constant:
    if (builder->GetInsertBlock() == nullptr) {
        markErrorInvalidConstant(expressionCompositeLiteral->getLocation());
        return nullptr;
    }

    llvm::AllocaInst *alloca = buildAlloca(type);
    shared_ptr<WrappedValue> wrappedValue = WrappedValue::wrappedValue(alloca, expressionCompositeLiteral->getValueType());
    buildAssignment(wrappedValue, expressionCompositeLiteral);
    return wrappedValue;
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionGrouping> expressionGrouping) {
    return wrappedValueForExpression(expressionGrouping->getSubExpression());
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionIfElse> expressionIfElse) {
    shared_ptr<Expression> conditionExpression = expressionIfElse->getConditionExpression();

    llvm::Function *fun = builder->GetInsertBlock()->getParent();
    shared_ptr<WrappedValue> conditionWrappedValue = wrappedValueForExpression(conditionExpression);
    if (conditionWrappedValue == nullptr)
        return nullptr;
    llvm::Value *conditionValue = conditionWrappedValue->getValue();

    llvm::BasicBlock *thenBlock = llvm::BasicBlock::Create(*context, "thenBlock", fun);
    llvm::BasicBlock *elseBlock = llvm::BasicBlock::Create(*context, "elseBlock");
    llvm::BasicBlock *mergeBlock = llvm::BasicBlock::Create(*context, "mergeBlock");

    if (expressionIfElse->getElseExpression() != nullptr) {
        builder->CreateCondBr(conditionValue, thenBlock, elseBlock);
    } else {
        builder->CreateCondBr(conditionValue, thenBlock, mergeBlock);
    }

    // Then
    scope->pushLevel();
    builder->SetInsertPoint(thenBlock);
    shared_ptr<WrappedValue> wrappedValue = wrappedValueForExpression(expressionIfElse->getThenExpression());
    scope->popLevel();
    if (wrappedValue == nullptr)
        return nullptr;
    llvm::Value *thenValue = wrappedValue->getValue();
    builder->CreateBr(mergeBlock);
    thenBlock = builder->GetInsertBlock();

    // Else
    llvm::Value *elseValue = nullptr;
    if (expressionIfElse->getElseExpression() != nullptr) {
        scope->pushLevel();
        fun->insert(fun->end(), elseBlock);
        builder->SetInsertPoint(elseBlock);
        shared_ptr<WrappedValue> wrappedElseValue = wrappedValueForExpression(expressionIfElse->getElseExpression());
        scope->popLevel();
        if (wrappedElseValue == nullptr)
            return nullptr;
        elseValue = wrappedElseValue->getValue();
        builder->CreateBr(mergeBlock);
        elseBlock = builder->GetInsertBlock();
    }

    // Merge
    fun->insert(fun->end(), mergeBlock);
    builder->SetInsertPoint(mergeBlock);

    // we can only have a return value if else is also present and both then & else return the same type
    if (thenValue == nullptr || thenValue->getType()->isVoidTy() || elseValue == nullptr || thenValue->getType() != elseValue->getType()) {
        return WrappedValue::wrappedNone(typeVoid, expressionIfElse->getValueType());
    } else {
        llvm::PHINode *phi = builder->CreatePHI(thenValue->getType(), 2, "ifElseResult");
        phi->addIncoming(thenValue, thenBlock);
        phi->addIncoming(elseValue, elseBlock);

        return WrappedValue::wrappedValue(phi, expressionIfElse->getValueType());
    }
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionLiteral> expressionLiteral) {
    llvm::Value *resultValue = nullptr;
    switch (expressionLiteral->getValueType()->getKind()) {
        case ValueTypeKind::BOOL:
            resultValue = llvm::ConstantInt::getBool(typeBool, expressionLiteral->getBoolValue());
            break;

        case ValueTypeKind::UINT: {
            resultValue = llvm::ConstantInt::get(
                typeInt,
                clampedInteger(expressionLiteral->getUIntValue(), typeInt, false)
            );
            break;
        }
        case ValueTypeKind::U8: {
            resultValue = llvm::ConstantInt::get(
                typeI8,
                clampedInteger(expressionLiteral->getUIntValue(), typeI8, false)
            );
            break;
        }
        case ValueTypeKind::U16: {
            resultValue = llvm::ConstantInt::get(
                typeI16,
                clampedInteger(expressionLiteral->getUIntValue(), typeI16, false)
            );
            break;
        }
        case ValueTypeKind::U32: {
            resultValue = llvm::ConstantInt::get(
                typeI32,
                clampedInteger(expressionLiteral->getUIntValue(), typeI32, false)
            );
            break;
        }
        case ValueTypeKind::U64: {
            resultValue = llvm::ConstantInt::get(
                typeI64,
                clampedInteger(expressionLiteral->getUIntValue(), typeI64, false)
            );
            break;
        }

        case ValueTypeKind::SINT: {
            resultValue = llvm::ConstantInt::get(
                typeInt,
                clampedInteger(expressionLiteral->getUIntValue(), typeInt, true)
            );
            break;
        }
        case ValueTypeKind::S8: {
            resultValue = llvm::ConstantInt::get(
                typeI8,
                clampedInteger(expressionLiteral->getUIntValue(), typeI8, true)
            );
            break;
        }
        case ValueTypeKind::S16: {
            resultValue = llvm::ConstantInt::get(
                typeI16,
                clampedInteger(expressionLiteral->getUIntValue(), typeI16, true)
            );
            break;
        }
        case ValueTypeKind::S32: {
            resultValue = llvm::ConstantInt::get(
                typeI32,
                clampedInteger(expressionLiteral->getUIntValue(), typeI32, true)
            );
            break;
        }
        case ValueTypeKind::S64: {
            resultValue = llvm::ConstantInt::get(
                typeI64,
                clampedInteger(expressionLiteral->getUIntValue(), typeI64, true)
            );
            break;
        }

        case ValueTypeKind::FLOAT:
            resultValue = llvm::ConstantFP::get(typeFloat, expressionLiteral->getFloatValue());
            break;

        case ValueTypeKind::F32:
            resultValue = llvm::ConstantFP::get(typeF32, expressionLiteral->getFloatValue());
            break;
        case ValueTypeKind::F64:
            resultValue = llvm::ConstantFP::get(typeF64, expressionLiteral->getFloatValue());
            break;

        case ValueTypeKind::A: {
            llvm::Constant *ptrInt = llvm::ConstantInt::get(typePtrInt, expressionLiteral->getUIntValue());
            resultValue = builder->CreateIntToPtr(ptrInt, typePtr, format("int_to_ptr-{}", string(ptrInt->getName())));
            break;
        }

        default:
            break;
    }

    if (resultValue == nullptr) {
        markErrorInvalidLiteral(expressionLiteral->getLocation(), expressionLiteral->getValueType());
        return nullptr;
    }

    return WrappedValue::wrappedValue(resultValue, expressionLiteral->getValueType());
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionMatch> expressionMatch) {
    llvm::Function *fun = builder->GetInsertBlock()->getParent();

    shared_ptr<WrappedValue> switchWrappedValue = wrappedValueForExpression(expressionMatch->getSwitchExpression());
    if (switchWrappedValue == nullptr)
        return nullptr;

    llvm::BasicBlock *caseNextConditionBlock = llvm::BasicBlock::Create(*context, "caseNextConditionBlock");
    llvm::BasicBlock *mergeBlock = llvm::BasicBlock::Create(*context, "mergeBlock");

    builder->CreateBr(caseNextConditionBlock);

    vector<pair<llvm::Value*, llvm::BasicBlock*>> llvmCasePairs;

    // handle each of the patterns
    for (pair<shared_ptr<Pattern>, shared_ptr<Expression>> &casePair : expressionMatch->getCasePairs()) {
        llvm::BasicBlock *caseBlock = llvm::BasicBlock::Create(*context, "caseBlock");
    
        // case condition
        scope->pushLevel();
        fun->insert(fun->end(), caseNextConditionBlock);
        builder->SetInsertPoint(caseNextConditionBlock);
        llvm::Value *caseConditionValue = valueForMatch(switchWrappedValue, casePair.first);
        scope->popLevel();
        if (caseConditionValue == nullptr)
            return nullptr;

        // case branch
        caseNextConditionBlock = llvm::BasicBlock::Create(*context, "caseNextConditionBlock");
        builder->CreateCondBr(caseConditionValue, caseBlock, caseNextConditionBlock);

        // case block
        scope->pushLevel();
        fun->insert(fun->end(), caseBlock);
        builder->SetInsertPoint(caseBlock);

        // cast to enum field
        shared_ptr<WrappedValue> enumFieldWrappedValue = WrappedValue::wrappedValue(switchWrappedValue->getValue(), casePair.first->getValueType());
        scope->setAnonymousWrappedValue(enumFieldWrappedValue);

        shared_ptr<WrappedValue> wrappedCaseValue = wrappedValueForExpression(casePair.second);
        if (wrappedCaseValue == nullptr)
            return nullptr;
        llvm::Value *caseValue = wrappedCaseValue->getValue();
        builder->CreateBr(mergeBlock);
        caseBlock = builder->GetInsertBlock();
        scope->popLevel();

        // append to values used by phi
        llvmCasePairs.push_back(pair(caseValue, caseBlock));
    }

    // Handle else block, if exists
    if (expressionMatch->getElseExpression() != nullptr) {
        scope->pushLevel();
        fun->insert(fun->end(), caseNextConditionBlock);
        builder->SetInsertPoint(caseNextConditionBlock);
        shared_ptr<WrappedValue> wrappedElseValue = wrappedValueForExpression(expressionMatch->getElseExpression());
        if (wrappedElseValue == nullptr)
            return nullptr;
        llvm::Value *elseValue = wrappedElseValue->getValue();
        builder->CreateBr(mergeBlock);
        caseNextConditionBlock = builder->GetInsertBlock();
        scope->popLevel();

        llvmCasePairs.push_back(pair(elseValue, caseNextConditionBlock));
    // Otherwise just jump to merge
    } else {
        fun->insert(fun->end(), caseNextConditionBlock);
        builder->SetInsertPoint(caseNextConditionBlock);
        builder->CreateBr(mergeBlock);
        caseNextConditionBlock = builder->GetInsertBlock();
    }

    // Merge
    fun->insert(fun->end(), mergeBlock);
    builder->SetInsertPoint(mergeBlock);

    // non-exhaustive match
    if (expressionMatch->getValueType()->isNone()) {
        return WrappedValue::wrappedNone(typeVoid, ValueTypeSimple::NONE);
    // exhaustive match
    } else {
        llvm::Type *matchType = llvmTypeForValueType(expressionMatch->getValueType());
        if (matchType == nullptr)
            return nullptr;
        llvm::PHINode *phi = builder->CreatePHI(matchType, llvmCasePairs.size());
        for (pair<llvm::Value*, llvm::BasicBlock*> &llvmCasePair : llvmCasePairs) {
            phi->addIncoming(llvmCasePair.first, llvmCasePair.second);
        }
        return WrappedValue::wrappedValue(phi, expressionMatch->getValueType());
    }
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionUnary> expressionUnary) {
    shared_ptr<ValueType> valueType = expressionUnary->getSubExpression()->getValueType();
    llvm::Value *value = wrappedValueForExpression(expressionUnary->getSubExpression())->getValue();

    llvm::Value *resultValue;
    switch (expressionUnary->getOperation()) {
        case ExpressionUnaryOperation::BIT_NOT:
        case ExpressionUnaryOperation::NOT: {
            if (valueType->isBool() || valueType->isInteger())
                resultValue = builder->CreateNot(value);
            break;
        }
        case ExpressionUnaryOperation::MINUS: {
            if (valueType->isUnsignedInteger()) {
                resultValue = builder->CreateNeg(value);
            } else if (valueType->isSignedInteger()) {
                resultValue = builder->CreateNSWNeg(value);
            } else if (valueType->isFloat()) {
                resultValue = builder->CreateFNeg(value);
            }
            break;
        }
        case ExpressionUnaryOperation::PLUS: {
            if (valueType->isNumeric())
                resultValue = value;
            break;
        }
    }

    if (resultValue == nullptr) {
        markErrorInvalidOperationUnary(expressionUnary->getLocation(), expressionUnary->getOperation(), valueType);
        return nullptr;
    }

    return WrappedValue::wrappedValue(resultValue, expressionUnary->getValueType());
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForExpression(shared_ptr<ExpressionValue> expressionValue) {
    llvm::Value *sourceValue = nullptr;
    llvm::Value *sourcePointerValue = nullptr;
    llvm::Type *sourceType = nullptr;

    bool isIt = expressionValue->getIdentifier() == "it";
    shared_ptr<WrappedValue> wrappedPitValue = scope->getWrappedValue(".pit");
    shared_ptr<WrappedValue> wrappedValue = scope->getWrappedValue(expressionValue->getIdentifier());
    llvm::Value *fun = scope->getFunction(expressionValue->getIdentifier());
    // is it reference to blob's implicit `it`?
    if (isIt && wrappedPitValue != nullptr) {
        // extract value from the passed in `.pit` pointer
        sourceValue = nullptr;
        sourcePointerValue = wrappedPitValue->getValue();
        sourceType = llvmTypeForValueType(expressionValue->getValueType());
    } else if (wrappedValue != nullptr) {
        sourceValue = nullptr;
        sourcePointerValue = wrappedValue->getPointerValue();
        sourceType = llvmTypeForValueType(expressionValue->getValueType());
    } else if (fun != nullptr) {
        sourceValue = fun;
        sourcePointerValue = nullptr;
        sourceType = fun->getType();
    }

    if (sourceValue == nullptr && sourcePointerValue == nullptr) {
        markErrorNotDefined(expressionValue->getLocation(), format("variable \"{}\"", expressionValue->getIdentifier()));
        return nullptr;
    }

    return wrappedValueForValue(sourceValue, sourcePointerValue, sourceType, expressionValue);
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForBuiltIn(shared_ptr<WrappedValue> parentWrappedValue, shared_ptr<Expression> parentExpression, shared_ptr<Expression> expression) {
    bool isAdr = false;
    bool isBit = false;
    bool isCount = false;
    bool isSize = false;
    bool isTag = false;
    bool isVadr = false;
    bool isVal = false;

    shared_ptr<ExpressionValue> expressionValue = dynamic_pointer_cast<ExpressionValue>(expression);
    shared_ptr<ExpressionCall> expressionCall = dynamic_pointer_cast<ExpressionCall>(expression);

    if (expressionValue != nullptr) {
        isAdr = expressionValue->getIdentifier() == "adr";
        isBit = expressionValue->getIdentifier() == "bit";
        isCount = expressionValue->getIdentifier() == "count";
        isSize = expressionValue->getIdentifier() == "size";
        isTag = expressionValue->getIdentifier() == "tag";
        isVadr = expressionValue->getIdentifier() == "vadr";
        isVal = expressionValue->getIdentifier() == "val";
    } else if (expressionCall != nullptr) {
        isVal = expressionCall->getName() == "val";
    }

    // Return quickly if not a built-in
    if (!isAdr && !isBit && !isCount && !isSize && !isTag && !isVadr && !isVal)
        return nullptr;

    // Do the appropriate built-in operation
    // parent data
    if (parentWrappedValue->isArray() && isCount) {
        return WrappedValue::wrappedUIntValue(typeInt, parentWrappedValue->getArrayType()->getNumElements(), ValueTypeSimple::UINT);
    // parent pointer
    } else if (parentWrappedValue->isPtr() && isVal) {
        shared_ptr<ValueType> pointeeValueType = dynamic_pointer_cast<ValueTypePtr>(parentExpression->getValueType())->getPointeeValueType();
        if (pointeeValueType == nullptr) {
            markErrorNoTypeForPointer(parentExpression->getLocation());
            return nullptr;
        }
        llvm::Type *pointeeType = llvmTypeForValueType(pointeeValueType);
        if (pointeeType == nullptr) {
            markErrorNoTypeForPointer(parentExpression->getLocation());
            return nullptr; 
        }
        return wrappedValueForValue(nullptr, parentWrappedValue->getValue(), pointeeType, expression);
    } else if (parentWrappedValue->isPtr() && isVadr) {
        llvm::Value *pointerValue = parentWrappedValue->getValue();
        llvm::Value *alloca = buildAlloca(typePtr, format("a_vadr-{}", string(pointerValue->getName())));
        llvm::StoreInst *store = builder->CreateStore(pointerValue, alloca);
        if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(parentWrappedValue->getValueType()))
            store->setVolatile(valueTypePtr->getIsVolatile());
        return WrappedValue::wrappedValue(alloca, ValueTypeSimple::A);
    // parent proto
    } else if (parentWrappedValue->isProtoStruct() && isVadr) {
        string protoName = dynamic_pointer_cast<ValueTypeProto>(parentWrappedValue->getValueType())->getSymbolName()->getGlobalName();
        llvm::StructType *structType = scope->getProtoStructType(protoName);
        // pointer to implementing blob is at index 0
        llvm::Value *index[] = {
            builder->getInt32(0),
            builder->getInt32(0)
        };
        llvm::Value *memberPtr = builder->CreateGEP(structType, parentWrappedValue->getPointerValue(), index);
        llvm::LoadInst *pointerLoad = builder->CreateLoad(typePtr, memberPtr);
        if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(parentWrappedValue->getValueType()))
            pointerLoad->setVolatile(valueTypePtr->getIsVolatile());
        return WrappedValue::wrappedValue(pointerLoad, ValueTypeSimple::A);
    // parent enum
    } else if (parentWrappedValue->isEnumStruct() && isTag) {
        // Load tag at index 0
        llvm::Value *index[] = {
            builder->getInt32(0),
            builder->getInt32(0)
        };
        llvm::Value *tagMemberPtr = builder->CreateGEP(typeEnumStruct, parentWrappedValue->getPointerValue(), index);
        llvm::LoadInst *tagMemberLoad = builder->CreateLoad(typeInt, tagMemberPtr);
        return WrappedValue::wrappedValue(tagMemberLoad, ValueTypeSimple::UINT);
    } else if (parentWrappedValue->isEnumStruct() && isVal) {
        // load payload at index 1
        llvm::Value *index[] = {
            builder->getInt32(0),
            builder->getInt32(1)
        };
        llvm::Value *payloadMemberPtr = builder->CreateGEP(typeEnumStruct, parentWrappedValue->getPointerValue(), index);
        llvm::LoadInst *payloadMemberLoad = builder->CreateLoad(typeBoxed, payloadMemberPtr);
        return WrappedValue::wrappedValue(
            payloadMemberLoad,
            parentWrappedValue->getValueType()->toEnumField()->getPayloadValueType()
        );
    // adr
    } else if (isAdr) {
        llvm::Value *pointerValue = parentWrappedValue->getPointerValue();
        llvm::Value *alloca = buildAlloca(typePtr, format("a_adr-{}", string(pointerValue->getName())));
        llvm::StoreInst *store = builder->CreateStore(pointerValue, alloca);
        if (parentWrappedValue->getValueType()->isPtr())
            store->setVolatile(parentWrappedValue->getValueType()->toPtr()->getIsVolatile());
        return WrappedValue::wrappedValue(alloca, ValueTypeSimple::A);
    // size
    } else if (isSize) {
        int sizeInBytes = sizeInBitsForType(parentWrappedValue->getType()) / 8;
        if (sizeInBytes <= 0)
            return nullptr;
        return WrappedValue::wrappedUIntValue(typeInt, sizeInBytes, ValueTypeSimple::UINT);
    } else if (isBit) {
        llvm::Value *value = parentWrappedValue->getValue();
        if (value == nullptr)
            return nullptr;
        llvm::Value *indexValue = wrappedValueForExpression(expressionValue->getIndexExpression())->getValue();
        if (indexValue == nullptr)
            return nullptr;
        indexValue = builder->CreateZExt(indexValue, typeInt);
        return WrappedValue::wrappedBit(value, parentWrappedValue->getPointerValue(), indexValue);
    }

    return nullptr;
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForCall(llvm::Value *callee, llvm::FunctionType *funType, const vector<llvm::Value*> &implicitArguments, const vector<shared_ptr<Expression>> &argumentExpressions, shared_ptr<ValueType> valueType) {
    vector<llvm::Value*> argValues;

    // add implicit arguments
    for (llvm::Value *implicitArgValue : implicitArguments)
        argValues.push_back(implicitArgValue);

    int implicitArgumentsCount = implicitArguments.size();

    // add explicit arguments
    for (int i=implicitArgumentsCount; i < funType->getNumParams(); i++) {
        shared_ptr<Expression> argumentExpression = argumentExpressions.at(i - implicitArgumentsCount);
        shared_ptr<WrappedValue> wrappedValue = wrappedValueForExpression(argumentExpression);
        if (wrappedValue == nullptr)
            return nullptr;
        argValues.push_back(wrappedValue->getValue());
    }

    return WrappedValue::wrappedValue(
        builder->CreateCall(funType, callee, llvm::ArrayRef(argValues)),
        valueType
    );
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForCast(shared_ptr<WrappedValue> sourceWrappedValue, shared_ptr<ValueType> targetValueType, bool shouldClamp) {
    // If the types are identical, ignore the cast
    if (sourceWrappedValue->getValueType()->isEqual(targetValueType))
        return sourceWrappedValue;

    llvm::Type *sourceType = sourceWrappedValue->getType();
    llvm::Type *targetType = llvmTypeForValueType(targetValueType);

    // Figure out source type
    bool isSourceUInt = false;
    bool isSourceSInt = false;
    bool isSourceFloat = false;
    bool isSourceAddress = false;
    bool isSourcePointer = false;
    bool isSourceData = false;
    bool isSourceBoxed = false;
    bool isSourceEnum = false;
    bool isSourceBlob = false;
    int sourceSize = 0;

    // Unbox source type if required
    ValueTypeKind sourceValueTypeKind = sourceWrappedValue->getValueType()->getKind();
    switch (sourceValueTypeKind) {
        case ValueTypeKind::UINT:
            isSourceUInt = true;
            sourceSize = sourceWrappedValue->getValue()->getType()->getIntegerBitWidth();
            break;
        case ValueTypeKind::U8:
            isSourceUInt = true;
            sourceSize = 8;
            break;
        case ValueTypeKind::U16:
            isSourceUInt = true;
            sourceSize = 16;
            break;
        case ValueTypeKind::U32:
            isSourceUInt = true;
            sourceSize = 32;
            break;
        case ValueTypeKind::U64:
            isSourceUInt = true;
            sourceSize = 64;
            break;
        case ValueTypeKind::SINT:
            isSourceSInt = true;
            sourceSize = sourceType->getIntegerBitWidth();
            break;
        case ValueTypeKind::S8:
            isSourceSInt = true;
            sourceSize = 8;
            break;
        case ValueTypeKind::S16:
            isSourceSInt = true;
            sourceSize = 16;
            break;
        case ValueTypeKind::S32:
            isSourceSInt = true;
            sourceSize = 32;
            break;
        case ValueTypeKind::S64:
            isSourceSInt = true;
            sourceSize = 64;
            break;
        case ValueTypeKind::FLOAT:
            isSourceFloat = true;
            sourceSize = 32;
            break;
        case ValueTypeKind::F32:
            isSourceFloat = true;
            sourceSize = 32;
            break;
        case ValueTypeKind::F64:
            isSourceFloat = true;
            sourceSize = 64;
            break;
        case ValueTypeKind::A:
            isSourceAddress = true;
            sourceSize = typePtrInt->getBitWidth();
            break;
        case ValueTypeKind::PTR:
            isSourcePointer = true;
            sourceSize = typePtrInt->getBitWidth();
            break;
        case ValueTypeKind::DATA: {
            isSourceData = true;
            if (shared_ptr<Expression> countExpression = sourceWrappedValue->getValueType()->toData()->getCountExpression()) {
                shared_ptr<WrappedValue> countWrappedValue = wrappedValueForExpression(countExpression);
                if (countWrappedValue == nullptr)
                    return nullptr;
                optional<int> oElementesCount = countWrappedValue->getConstantInt();
                if (!oElementesCount)
                    return nullptr;
                sourceSize = *oElementesCount;
            }
            break;
        }
        case ValueTypeKind::BOXED: {
            isSourceBoxed = true;
            sourceSize = typeBoxed->getIntegerBitWidth();
            break;
        }
        case ValueTypeKind::ENUM: 
        case ValueTypeKind::ENUM_FIELD: {
            isSourceEnum = true;
            break;
        }
        case ValueTypeKind::BLOB: {
            isSourceBlob = true;
            break;
        }
        default:
            break;
    }

    // Figure out target type
    bool isTargetUInt = false;
    bool isTargetSInt = false;
    bool isTargetFloat = false;
    bool isTargetAddress = false;
    bool isTargetPointer = false;
    bool isTargetData = false;
    bool isTargetBoxed = false;
    bool isTargetEnum = false;
    bool isTargetBlob = false;
    int targetSize = 0;

    // Unwrap target type if required
    ValueTypeKind targetValueTypeKind = targetValueType->getKind();
    switch (targetValueTypeKind) {
        case ValueTypeKind::UINT:
            isTargetUInt = true;
            targetSize = typeInt->getBitWidth();
            if (sourceSize > targetSize) {
                targetSize = sourceSize;
                targetType = sourceType;
            }
            break;
        case ValueTypeKind::U8:
            isTargetUInt = true;
            targetSize = 8;
            break;
        case ValueTypeKind::U16:
            isTargetUInt = true;
            targetSize = 16;
            break;
        case ValueTypeKind::U32:
            isTargetUInt = true;
            targetSize = 32;
            break;
        case ValueTypeKind::U64:
            isTargetUInt = true;
            targetSize = 64;
            break;
        case ValueTypeKind::SINT:
            isTargetSInt = true;
            targetSize = typeInt->getBitWidth();
            if (sourceSize > targetSize) {
                targetSize = sourceSize;
                targetType = sourceType;
            }
            break;
        case ValueTypeKind::S8:
            isTargetSInt = true;
            targetSize = 8;
            break;
        case ValueTypeKind::S16:
            isTargetSInt = true;
            targetSize = 16;
            break;
        case ValueTypeKind::S32:
            isTargetSInt = true;
            targetSize = 32;
            break;
        case ValueTypeKind::S64:
            isTargetSInt = true;
            targetSize = 64;
            break;
        case ValueTypeKind::FLOAT:
            isTargetFloat = true;
            targetSize = 32;
            break;
        case ValueTypeKind::F32:
            isTargetFloat = true;
            targetSize = 32;
            break;
        case ValueTypeKind::F64:
            isTargetFloat = true;
            targetSize = 64;
            break;
        case ValueTypeKind::A:
            isTargetAddress = true;
            targetSize = typePtrInt->getBitWidth();
            break;
        case ValueTypeKind::PTR:
            isTargetPointer = true;
            targetSize = typePtrInt->getBitWidth();
            break;
        case ValueTypeKind::DATA: {
            isTargetData = true;
            if (shared_ptr<Expression> countExpression = targetValueType->toData()->getCountExpression()) {
                shared_ptr<WrappedValue> countWrappedValue = wrappedValueForExpression(countExpression);
                if (countWrappedValue == nullptr)
                    return nullptr;
                optional<int> oElementesCount = countWrappedValue->getConstantInt();
                if (!oElementesCount)
                    return nullptr;
                targetSize = *oElementesCount;
            }
            break;
        }
        case ValueTypeKind::BOXED: {
            isTargetBoxed = true;
            targetSize = typeBoxed->getIntegerBitWidth();
            break;
        }
        case ValueTypeKind::ENUM:
        case ValueTypeKind::ENUM_FIELD: {
            isTargetEnum = true;
            break;
        }
        case ValueTypeKind::BLOB: {
            isTargetBlob = true;
            break;
        }
        default:
            break;
    }

    // uint to int+
    if (isSourceUInt && (isTargetUInt || isTargetSInt) && targetSize >= sourceSize) {
        return WrappedValue::wrappedValue(
            builder->CreateZExt(sourceWrappedValue->getValue(), targetType),
            targetValueType
        );
    // uint to int-
    } if (isSourceUInt && (isTargetUInt || isTargetSInt) && targetSize < sourceSize) {
        llvm::Value *value = sourceWrappedValue->getValue();
        if (shouldClamp) {
            // clamp to the max value
            value = builder->CreateBinaryIntrinsic(
                llvm::Intrinsic::umin,
                value,
                llvm::ConstantInt::get(
                    sourceWrappedValue->getType(),
                    llvm::APInt::getMaxValue(targetSize).zext(sourceSize)
                )
            );
        }
        // truncate value
        return WrappedValue::wrappedValue(
            builder->CreateTrunc(value, targetType),
            targetValueType
        );
    // sint to sint+
    } else if (isSourceSInt && isTargetSInt && targetSize >= sourceSize) {
        return WrappedValue::wrappedValue(
            builder->CreateSExt(sourceWrappedValue->getValue(), targetType),
            targetValueType
        );
    // sint to sint-
    } else if (isSourceSInt && isTargetSInt && targetSize < sourceSize) {
        llvm::Value *value = sourceWrappedValue->getValue();
        if (shouldClamp) {
            // clamp to the max value
            value = builder->CreateBinaryIntrinsic(
                llvm::Intrinsic::smin,
                value,
                llvm::ConstantInt::get(
                    sourceWrappedValue->getType(),
                    llvm::APSInt::getMaxValue(targetSize, false).sext(sourceSize)
                )
            );
            // clamp to the min value
            value = builder->CreateBinaryIntrinsic(
                llvm::Intrinsic::smax,
                value,
                llvm::ConstantInt::get(
                    sourceWrappedValue->getType(),
                    llvm::APSInt::getMinValue(targetSize, false).sext(sourceSize)
                )
            );
        }
        // truncate value
        return WrappedValue::wrappedValue(
            builder->CreateTrunc(value, targetType),
            targetValueType
        );
    // sint to uint+
    } else if (isSourceSInt && isTargetUInt && targetSize >= sourceSize) {
        llvm::Value *value = sourceWrappedValue->getValue();
        if (shouldClamp) {
            // clamp to 0
            value = builder->CreateBinaryIntrinsic(
                llvm::Intrinsic::smax,
                sourceWrappedValue->getValue(),
                llvm::ConstantInt::get(sourceWrappedValue->getType(), 0)
            );
        }
        // extend value
        return WrappedValue::wrappedValue(
            builder->CreateZExt(value, targetType),
            targetValueType
        );
    // sint to uint-
    } else if (isSourceSInt && isTargetUInt && targetSize < sourceSize) {
        llvm::Value *value = sourceWrappedValue->getValue();
        if (shouldClamp) {
            // clamp to the max value
            value = builder->CreateBinaryIntrinsic(
                llvm::Intrinsic::smin,
                value,
                llvm::ConstantInt::get(
                    targetType,
                    llvm::APSInt::getMaxValue(targetSize, true).zext(sourceSize)
                )
            );
            // clamp to 0
            value = builder->CreateBinaryIntrinsic(
                llvm::Intrinsic::smax,
                value,
                llvm::ConstantInt::get(sourceWrappedValue->getType(), 0)
            );
        }
        // truncate value
        return WrappedValue::wrappedValue(
            builder->CreateTrunc(value, targetType),
            targetValueType
        );
    // uint to float
    } else if (isSourceUInt && isTargetFloat) {
        return WrappedValue::wrappedValue(
            builder->CreateUIToFP(sourceWrappedValue->getValue(), targetType),
            targetValueType
        );
    // sint to float
    } else if (isSourceSInt && isTargetFloat) {
        return WrappedValue::wrappedValue(
            builder->CreateSIToFP(sourceWrappedValue->getValue(), targetType),
            targetValueType
        );
    // float to float+
    } else if (isSourceFloat && isTargetFloat && targetSize >= sourceSize) {
        return WrappedValue::wrappedValue(
            builder->CreateFPExt(sourceWrappedValue->getValue(), targetType),
            targetValueType
        );
    // float to float-
    } else if (isSourceFloat && isTargetFloat && targetSize < sourceSize) {
        return WrappedValue::wrappedValue(
            builder->CreateFPTrunc(sourceWrappedValue->getValue(), targetType),
            targetValueType
        );
    // float to uint
    } else if (isSourceFloat && isTargetUInt) {
        return WrappedValue::wrappedValue(
            builder->CreateFPToUI(sourceWrappedValue->getValue(), targetType),
            targetValueType
        );
    // float to sint
    } else if (isSourceFloat && isTargetSInt) {
        return WrappedValue::wrappedValue(
            builder->CreateFPToSI(sourceWrappedValue->getValue(), targetType),
            targetValueType
        );
    // uint to a
    } else if (isSourceUInt && isTargetAddress) {
        llvm::Value *sourceValue = sourceWrappedValue->getValue();
        return WrappedValue::wrappedValue(
            builder->CreateIntToPtr(sourceValue, typePtr, format("uint_to_ptr-{}", string(sourceValue->getName()))),
            targetValueType
        );
    // a to ptr
    } else if (isSourceAddress && isTargetPointer) {
        llvm::Value *sourceValue = sourceWrappedValue->getValue();
        return WrappedValue::wrappedValue(sourceValue, targetValueType);
    // a to uint
    } else if (isSourceAddress && isTargetUInt) {
        llvm::Value *sourceValue = sourceWrappedValue->getValue();
        return WrappedValue::wrappedValue(
            builder->CreatePtrToInt(sourceValue, targetType, format("a_to_uint-{}", string(sourceValue->getName()))),
            targetValueType
        );
    // data to data
    } else if (isSourceData && isTargetData) {
        llvm::AllocaInst *targetAlloca = buildAlloca(targetType);

        int elementsCount = sourceSize;
        if (targetSize < sourceSize || sourceSize == 0)
            elementsCount = targetSize;
        int elementSize = sizeInBitsForType(sourceWrappedValue->getArrayType()->getElementType()) / 8;

        bool areElementTypesSame = dynamic_pointer_cast<ValueTypeData>(sourceWrappedValue->getValueType())->getElementValueType()->isEqual(dynamic_pointer_cast<ValueTypeData>(targetValueType)->getElementValueType());

        // Do we just adjust the count or do we need to cast each of the element
        if (areElementTypesSame) {
            builder->CreateMemCpy(
                targetAlloca,
                llvm::MaybeAlign(1),
                sourceWrappedValue->getPointerValue(),
                llvm::MaybeAlign(1),
                elementsCount * elementSize
            );
        } else {
            // iterate over each of the member
            for (int i=0; i<elementsCount; i++) {
                llvm::Value *index[] = {
                    builder->getInt32(0),
                    builder->getInt32(i)
                };

                // constant or non-constant copy?
                llvm::Value *sourceMemberValue;
                if (llvm::Constant *sourceConstantValue = sourceWrappedValue->getConstantValue()) {
                    sourceMemberValue = sourceConstantValue->getAggregateElement(i);
                } else {
                    llvm::Value *sourceMemberPtr = builder->CreateGEP(sourceWrappedValue->getArrayType(), sourceWrappedValue->getPointerValue(), index);
                    sourceMemberValue = builder->CreateLoad(sourceWrappedValue->getArrayType()->getArrayElementType(), sourceMemberPtr);
                    if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(sourceWrappedValue->getValueType()))
                        ((llvm::LoadInst*)sourceMemberValue)->setVolatile(valueTypePtr->getIsVolatile());
                }

                // cast the individual source member to target type
                shared_ptr<WrappedValue> castSourceMemberValue = wrappedValueForCast(
                    WrappedValue::wrappedValue(
                        sourceMemberValue,
                        dynamic_pointer_cast<ValueTypeData>(sourceWrappedValue->getValueType())->getElementValueType()
                    ),
                    dynamic_pointer_cast<ValueTypeData>(targetValueType)->getElementValueType(),
                    shouldClamp
                );
                if (castSourceMemberValue == nullptr)
                    return nullptr;

                // get the target member
                llvm::Value *targetMemberPtr = builder->CreateGEP(targetType, targetAlloca, index);

                // and finally store source member in the target member
                llvm::StoreInst *store = builder->CreateStore(castSourceMemberValue->getValue(), targetMemberPtr);
                if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(targetValueType))
                    store->setVolatile(valueTypePtr->getIsVolatile());
            }
        }

        return WrappedValue::wrappedValue(targetAlloca, targetValueType);
    } else if (isTargetBoxed) {
        llvm::Value *bitcastValue;
        if (targetSize > sourceSize) {
            bitcastValue = builder->CreateBitOrPointerCast(sourceWrappedValue->getValue(), llvm::Type::getIntNTy(*context, sourceSize), "a00_");
            bitcastValue = builder->CreateZExt(bitcastValue, typeBoxed, "b00_");
        } else {
            bitcastValue = builder->CreateBitOrPointerCast(sourceWrappedValue->getValue(), typeBoxed, "c00_");
        }
        return WrappedValue::wrappedValue(
            bitcastValue,
            targetValueType
        );
    } else if (isSourceBoxed) {
        llvm::Value *bitcastValue = sourceWrappedValue->getValue();
        if (targetSize < sourceSize)
            bitcastValue = builder->CreateTrunc(bitcastValue, llvm::Type::getIntNTy(*context, targetSize), "a01_");
        bitcastValue = builder->CreateBitOrPointerCast(bitcastValue, targetType, "b11_");
        return WrappedValue::wrappedValue(
            bitcastValue,
            targetValueType
        );
    // enum to enum
    } else if (isSourceEnum && isTargetEnum) {
        llvm::Value *sourceValue = sourceWrappedValue->getValue();
        return WrappedValue::wrappedValue(sourceValue, targetValueType);
    // blob to blob
    } else if (isSourceBlob && isTargetBlob) {
        llvm::StructType *sourceStructType = sourceWrappedValue->getStructType();
        llvm::StructType *targetStructType = llvm::dyn_cast<llvm::StructType>(targetType);
        llvm::AllocaInst *targetAlloca = buildAlloca(targetStructType);
        for (int i=0; i<sourceStructType->getStructNumElements(); i++) {
            llvm::Value *index[] = {
                builder->getInt32(0),
                builder->getInt32(i)
            };
            llvm::Value *sourceFieldPtr = builder->CreateGEP(sourceStructType, sourceWrappedValue->getPointerValue(), index);
            llvm::LoadInst *sourceLoad = builder->CreateLoad(sourceStructType->getElementType(i), sourceFieldPtr);

            llvm::Value *targetFieldPtr = builder->CreateGEP(targetStructType, targetAlloca, index);
            builder->CreateStore(sourceLoad, targetFieldPtr);
        }
        return WrappedValue::wrappedValue(targetAlloca, targetValueType);
    // any to ptr
    } else if (isTargetPointer) {
        llvm::Value *sourcePointerValue = sourceWrappedValue->getPointerValue();
        llvm::Value *alloca = buildAlloca(typePtr, format("a_ptr-{}", string(sourcePointerValue->getName())));
        llvm::StoreInst *store = builder->CreateStore(sourcePointerValue, alloca);
        if (sourceWrappedValue->getValueType()->isPtr())
            store->setVolatile(sourceWrappedValue->getValueType()->toPtr()->getIsVolatile());
        return WrappedValue::wrappedValue(alloca, targetValueType);
    } else {
        markErrorInvalidCast(targetValueType->getLocation());
        return nullptr;
    }
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForValue(llvm::Value *value, llvm::Value *pointerValue, llvm::Type *type, shared_ptr<Expression> expression) {
    if (builder->GetInsertBlock() == nullptr)
        return nullptr;

    if (shared_ptr<ExpressionValue> expressionValue = dynamic_pointer_cast<ExpressionValue>(expression)) {
        switch (expressionValue->getValueKind()) {
            case ExpressionValueKind::FUN:
            case ExpressionValueKind::SIMPLE:
            case ExpressionValueKind::BUILT_IN_VAL_SIMPLE: {
                if (value != nullptr) {
                    return WrappedValue::wrappedValue(value, expression->getValueType());
                } else {
                    return WrappedValue::wrappedPointerValue(
                        pointerValue,
                        expression->getValueType()
                    );
                }
            }
            case ExpressionValueKind::DATA: 
            case ExpressionValueKind::BUILT_IN_VAL_DATA: {
                llvm::Value *indexValue = wrappedValueForExpression(expressionValue->getIndexExpression())->getValue();
                if (indexValue == nullptr)
                    return nullptr;
                llvm::Value *index[] = {
                    builder->getInt32(0),
                    indexValue
                };
                llvm::Type *expType = llvm::ArrayType::get(llvmTypeForValueType(expression->getValueType()), 0); // TODO: this is hack and should be fixed
                llvm::ArrayType *sourceArrayType = llvm::dyn_cast<llvm::ArrayType>(expType);
                llvm::Value *sourceValue = value;
                if (sourceValue == nullptr)
                    sourceValue = pointerValue;
                llvm::Value *elementPtr = builder->CreateGEP(sourceArrayType, sourceValue, index, format("gep_data-{}", string(sourceValue->getName())));
                return WrappedValue::wrappedPointerValue(
                    elementPtr,
                    expression->getValueType()
                );
            }
            default: {
                break;
            }
        }
    } else if (shared_ptr<ExpressionCall> expressionCall = dynamic_pointer_cast<ExpressionCall>(expression)) {
        llvm::FunctionType *funType = llvm::dyn_cast<llvm::FunctionType>(type);
        return wrappedValueForCall(pointerValue, funType, {}, expressionCall->getArgumentExpressions(), expressionCall->getValueType());
    }
    return nullptr;
}

shared_ptr<WrappedValue> ModuleBuilder::wrappedValueForTypeBuiltIn(llvm::Type *type, shared_ptr<ExpressionValue> expression) {
    bool isSize = expression->getIdentifier() == "size";

    if (isSize) {
        int sizeInBytes = sizeInBitsForType(type) / 8;
        if (sizeInBytes <= 0)
            return nullptr;
        return WrappedValue::wrappedUIntValue(typeInt, sizeInBytes, expression->getValueType());
    }
    
    markErrorInvalidBuiltIn(expression->getLocation(), expression->getIdentifier());
    return nullptr;
}

// Pattern
llvm::Value *ModuleBuilder::valueForMatch(shared_ptr<WrappedValue> switchWrappedValue, shared_ptr<Pattern> pattern) {
    switch (switchWrappedValue->getValueType()->getKind()) {
        case ValueTypeKind::ENUM: {
            // Load tag at index 0
            llvm::Value *index[] = {
                builder->getInt32(0),
                builder->getInt32(0)
            };
            llvm::Value *tagMemberPtr = builder->CreateGEP(typeEnumStruct, switchWrappedValue->getPointerValue(), index);
            llvm::LoadInst *tagMemberLoad = builder->CreateLoad(typeInt, tagMemberPtr);

            // Get pattern tag
            llvm::Constant *tagValue = scope->getEnumFieldTagValue(pattern->getValueType()->toEnumField()->getEnumFieldSymbolName()->getGlobalName());
            if (tagValue == nullptr) {
                markErrorNotDefined(pattern->getLocation(), pattern->getValueType()->toEnumField()->getEnumFieldSymbolName()->getGlobalName());
                return nullptr;
            }

            return builder->CreateICmpEQ(tagMemberLoad, tagValue);
        }
        default:
            break;
    }

    markErrorInvalidPatternMatch(pattern->getLocation());
    return nullptr;
}

// Support

llvm::Type *ModuleBuilder::llvmTypeForValueType(shared_ptr<ValueType> valueType, bool shouldUnbox) {
    if (valueType == nullptr) {
        markErrorInvalidType(nullptr);
        return nullptr;
    }

    switch (valueType->getKind()) {
        case ValueTypeKind::NONE:
            return typeVoid;
        case ValueTypeKind::BOOL:
            return typeBool;
        case ValueTypeKind::UINT:
            return typeInt;
        case ValueTypeKind::U8:
            return typeI8;
        case ValueTypeKind::U16:
            return typeI16;
        case ValueTypeKind::U32:
            return typeI32;
        case ValueTypeKind::U64:
            return typeI64;
        case ValueTypeKind::SINT:
            return typeInt;
        case ValueTypeKind::S8:
            return typeI8;
        case ValueTypeKind::S16:
            return typeI16;
        case ValueTypeKind::S32:
            return typeI32;
        case ValueTypeKind::S64:
            return typeI64;
        case ValueTypeKind::FLOAT:
            return typeFloat;
        case ValueTypeKind::F32:
            return typeF32;
        case ValueTypeKind::F64:
            return typeF64;
        case ValueTypeKind::A:
            return typePtr;
        case ValueTypeKind::BOXED:
            if (shouldUnbox && dynamic_pointer_cast<ValueTypeBoxed>(valueType)->getBoxedValueType() != nullptr)
                return llvmTypeForValueType(valueType->toBoxed()->getBoxedValueType());
            else
                return typeBoxed;
        case ValueTypeKind::DATA: {
            if (valueType->toData()->getElementValueType() == nullptr)
                return nullptr;

            // sometimes the count can be empty (for example pointer to data)
            int elementsCount = 0;
            if (shared_ptr<Expression> countExpression = valueType->toData()->getCountExpression()) {
                shared_ptr<WrappedValue> countWrappedValue = wrappedValueForExpression(countExpression);
                if (countWrappedValue == nullptr)
                    return nullptr;
                optional<int> oElementesCount = countWrappedValue->getConstantInt();
                if (!oElementesCount)
                    return nullptr;
                elementsCount = *oElementesCount;
            }
            llvm::Type *subType = llvmTypeForValueType(valueType->toData()->getElementValueType());
            if (subType == nullptr)
                return nullptr;

            return llvm::ArrayType::get(subType, elementsCount);
        }
        case ValueTypeKind::BLOB: {
            string symbolName;
            if (valueType->toBlob()->getIsPacked()) {
                symbolName = valueType->toBlob()->getPackedSymbolName()->getGlobalName();
            } else {
                symbolName = valueType->toBlob()->getSymbolName()->getGlobalName();
            }
            llvm::StructType *structType = scope->getStructType(symbolName);
            if (structType == nullptr)
                markErrorNotDefined(nullptr, format("blob \"{}\"", symbolName));
            return structType;
        }
        case ValueTypeKind::ENUM:
        case ValueTypeKind::ENUM_FIELD: {
            return typeEnumStruct;
        }
        case ValueTypeKind::PROTO: {
            llvm::StructType *structType = scope->getProtoStructType(dynamic_pointer_cast<ValueTypeProto>(valueType)->getSymbolName()->getGlobalName());
            if (structType == nullptr)
                markErrorNotDefined(nullptr, format("proto \"{}\"", dynamic_pointer_cast<ValueTypeProto>(valueType)->getSymbolName()->getGlobalName()));
            return structType;
        }
        case ValueTypeKind::FUN: {
            // returnType
            llvm::Type *functionReturnType = llvmTypeForValueType(valueType->toFun()->getReturnValueType());

            // argument types
            vector<llvm::Type *> functionArgumentTypes;
            vector<shared_ptr<ValueType>> argumentTypes = dynamic_pointer_cast<ValueTypeFun>(valueType)->getArgumentValueTypes();
            for (shared_ptr<ValueType> &argumentType : argumentTypes) {
                llvm::Type *functionArgumentType = llvmTypeForValueType(argumentType);
                    if (functionArgumentType == nullptr)
                        return nullptr;
                    functionArgumentTypes.push_back(functionArgumentType);
            }

            return llvm::FunctionType::get(functionReturnType, functionArgumentTypes, false);
        }
        case ValueTypeKind::PTR: {
            return typePtr;
        }
        // If the type is composite then it is valid but has never beend promoted to an actual type,
        // because it's not used, so we just ignore it
        case ValueTypeKind::COMPOSITE: {
            return nullptr;
        }
        default:
            break;
    }

    markErrorInvalidType(valueType->getLocation());
    return nullptr;
}

int ModuleBuilder::sizeInBitsForType(llvm::Type *type) {
    return llvmModule->getDataLayout().getTypeAllocSizeInBits(type);
}

llvm::APInt ModuleBuilder::clampedInteger(uint64_t value, llvm::IntegerType *type, bool isSigned) {
    int bitsCount = type->getIntegerBitWidth();
    llvm::APInt literal(64, value);

    if (isSigned) {
        return llvm::APIntOps::umin(
            literal,
            llvm::APInt::getSignedMaxValue(bitsCount).zext(64)
        ).trunc(bitsCount);
    }
    return literal.truncUSat(bitsCount);
}

llvm::Value *ModuleBuilder::toVector(llvm::Value *value) {
    llvm::Value *vectorValue;

    if (value->getType()->isArrayTy()) {
        llvm::ArrayType *arrayType = llvm::dyn_cast<llvm::ArrayType>(value->getType());
        llvm::Type *elementType = arrayType->getElementType();
        int count = arrayType->getNumElements();

        vectorValue = llvm::PoisonValue::get(
            llvm::FixedVectorType::get(elementType, count)
        );

        for (int i=0; i<count; i++) {
            vectorValue = builder->CreateInsertElement(
                vectorValue,
                builder->CreateExtractValue(value, i),
                builder->getInt32(i)
            );
        }
    } else {
        vectorValue = builder->CreateVectorSplat(1, value);
    }

    return vectorValue;
}

//
// Error Handling
//

void ModuleBuilder::markFunctionError(const string &functionName, const string &message) {
    errors.push_back(Error::builderFunctionError(functionName, message));
}

void ModuleBuilder::markModuleError(const string &message) {
    errors.push_back(Error::builderModuleError(module->getName(), message));
}

void ModuleBuilder::markErrorAlreadyDefined(shared_ptr<Location> location, const string &name) {
    string message = format("{} has been already defined in scope", name);
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidConstraints(shared_ptr<Location> location, const string &functionName, const string &constraints) {
    string message = format("Constraints \"{}\" for function \"{}\" are invalid", constraints, functionName);
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidAssignment(shared_ptr<Location> location) {
    string message = "Invalid assignment";
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidBuiltIn(shared_ptr<Location> location, const string &name) {
    string message = format("Invalid built-in operation\"{}\"", name);
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidCast(shared_ptr<Location> location) {
    string message = "Invalid cast";
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidConstant(shared_ptr<Location> location) {
    string message = "Invalid constant";
    errors.push_back(Error::error(location, message));   
}

void ModuleBuilder::markErrorInvalidGlobal(shared_ptr<Location> location) {
    string message = "Invalid global";
    errors.push_back(Error::error(location, message));   
}

void ModuleBuilder::markErrorInvalidImport(shared_ptr<Location> location, const string &moduleName) {
    string message = format("Invalid import, llvmModule \"{}\" doesn't exist", moduleName);
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidLiteral(shared_ptr<Location> location, shared_ptr<ValueType> type) {
    string message = format("Invalid literal for type {}", Logger::toString(type));
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidMember(shared_ptr<Location> location, const string &blobName, const string &memberName) {
    string message = format("Invalid member \"{}\" for \"blob<{}>\"", memberName, blobName);
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidOperationBinary(shared_ptr<Location> location, ExpressionBinaryOperation operation, shared_ptr<ValueType> firstType, shared_ptr<ValueType> secondType) {
    string message = format(
        "Invalid binary operation {} for types {} and {}",
        Logger::toString(operation),
        Logger::toString(firstType),
        Logger::toString(secondType)
    );
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidOperationUnary(shared_ptr<Location> location, ExpressionUnaryOperation operation, shared_ptr<ValueType> type) {
    string message = format(
        "Invalid unary operation {} for type {}",
        Logger::toString(operation),
        Logger::toString(type)
    );
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidPatternMatch(std::shared_ptr<Location> location) {
    string message = "Invalid pattern match";
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorInvalidType(shared_ptr<Location> location) {
    string message = "Invalid type";
    errors.push_back(Error::error(location, message));   
}

void ModuleBuilder::markErrorUnexpected(shared_ptr<Location> location, const string &name) {
    string message = format("Unexpected {}", name);
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorNotDeclared(shared_ptr<Location> location, const string &name) {
    string message = format("{} is not declared in scope", name);
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorNotDefined(shared_ptr<Location> location, const string &name) {
    string message = format("{} is not defined in scope", name);
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::markErrorNoTypeForPointer(shared_ptr<Location> location) {
    string message = "Cannot find type for pointer";
    errors.push_back(Error::error(location, message));
}

void ModuleBuilder::debugPrint(const vector<llvm::Value *> &values) {
    llvm::outs() << ">--\n";
    for (llvm::Value *value : values) {
        llvm::outs() << "value: ";
        if (value != nullptr)
            value->print(llvm::outs());
        else
            llvm::outs() << "<null>";
        llvm::outs() << "\ntype: ";
        if (value != nullptr)
            value->getType()->print(llvm::outs());
        else
            llvm::outs() << "<null>";
        llvm::outs() << "\n";
    }
    llvm::outs() << "--<\n";
}

void ModuleBuilder::debugPrint(const vector<llvm::Type *> &types) {
    llvm::outs() << ">--\n";
    for (llvm::Type *type : types) {
        llvm::outs() << "type: ";
        if (type != nullptr)
            type->print(llvm::outs());
        else
            llvm::outs() << "<null>";
        llvm::outs() << "\n";
    }
    llvm::outs() << "--<\n";
}