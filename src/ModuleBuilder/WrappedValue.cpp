#include "WrappedValue.h"

#include "Parser/ValueType/ValueType.h"
#include "Parser/ValueType/ValueTypePtr.h"
#include "Parser/ValueType/ValueTypeSimple.h"

using namespace std;

// MARK: - Public

WrappedValue::WrappedValue() { }

void WrappedValue::setup(
    weak_ptr<llvm::Module> llvmModule,
    weak_ptr<llvm::IRBuilder<>> builder,
    function<llvm::Type *(shared_ptr<ValueType>, bool)> llvmTypeForValueType,
    function<llvm::AllocaInst *(llvm::Type*, string)> buildAlloca
) {
    WrappedValue::llvmModule = llvmModule;
    WrappedValue::builder = builder;
    WrappedValue::llvmTypeForValueType = llvmTypeForValueType;
    WrappedValue::buildAlloca = buildAlloca;
}

shared_ptr<WrappedValue> WrappedValue::wrappedValue(llvm::Value *value, shared_ptr<ValueType> valueType) {
    shared_ptr<WrappedValue> wrappedValue = make_shared<WrappedValue>();

    llvm::Type *type = WrappedValue::llvmTypeForValueType(valueType, true);
    llvm::Type *allocaType = WrappedValue::llvmTypeForValueType(valueType, false);
    wrappedValue->valueType = valueType;
    wrappedValue->type = type;

    // Load
    if (llvm::LoadInst *loadInst = llvm::dyn_cast<llvm::LoadInst>(value)) {
        wrappedValue->valueLambda = [loadInst]() {
            return loadInst;
        };
        wrappedValue->pointerValueLambda = [loadInst]() {
            return loadInst->getPointerOperand();
        };
    // Alloca
    } else if (llvm::AllocaInst *allocaInst = llvm::dyn_cast<llvm::AllocaInst>(value)) {
        wrappedValue->valueLambda = [type, allocaInst, valueType]() {
            llvm::LoadInst *load = WrappedValue::builder.lock()->CreateLoad(type, allocaInst, format("ld_wrp-{}", string(allocaInst->getName())));
            if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(valueType))
                load->setVolatile(valueTypePtr->getIsVolatile());
            return load;
        };
        wrappedValue->pointerValueLambda = [allocaInst]() { 
            return allocaInst;
        };
    // Call
    } else if (llvm::CallInst *callInst = llvm::dyn_cast<llvm::CallInst>(value)) {
        if (type->isVoidTy()) {
            wrappedValue->valueLambda = [type]() {
                return llvm::UndefValue::get(type);
            };
            wrappedValue->pointerValueLambda = [type]() {
                return llvm::UndefValue::get(type);
            };
        } else {
            wrappedValue->valueLambda = [callInst]() {
                return callInst;
            };
            wrappedValue->pointerValueLambda = [allocaType, callInst, valueType]() {
                llvm::AllocaInst *alloca = WrappedValue::buildAlloca(allocaType, "a_wrp");
                llvm::StoreInst *store = WrappedValue::builder.lock()->CreateStore(callInst, alloca);
                if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(valueType))
                    store->setVolatile(valueTypePtr->getIsVolatile());
                return alloca;
            };
        }
    // Function argument
    } else if (llvm::Argument *argument = llvm::dyn_cast<llvm::Argument>(value)) {
        wrappedValue->valueLambda = [argument]() {
            return argument;
        };
        wrappedValue->pointerValueLambda = [allocaType, argument, valueType]() {
            llvm::AllocaInst *alloca = WrappedValue::buildAlloca(allocaType, "");
            llvm::StoreInst *store = WrappedValue::builder.lock()->CreateStore(argument, alloca);
            if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(valueType))
                store->setVolatile(valueTypePtr->getIsVolatile());
            return alloca;
        };
    // Function
    } else if (llvm::Function *fun = llvm::dyn_cast<llvm::Function>(value)) {
        // it doesn't make sense to return a value to function
        wrappedValue->valueLambda = []() {
            return nullptr;
        };
        wrappedValue->pointerValueLambda = [fun]() {
            return fun;
        };
    // Global
    } else if (llvm::GlobalVariable *global = llvm::dyn_cast<llvm::GlobalVariable>(value)) {
        wrappedValue->valueLambda = [global, valueType]() {
            llvm::LoadInst *load = WrappedValue::builder.lock()->CreateLoad(global->getValueType(), global, format("ld_wrp-{}", string(global->getName())));
            if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(valueType))
                load->setVolatile(valueTypePtr->getIsVolatile());
            return load;
        };
        wrappedValue->pointerValueLambda = [global]() {
            return global;
        };
    // Constant
    } else if (llvm::Constant *constant = llvm::dyn_cast<llvm::Constant>(value)) {
        if (value->getType()->isVoidTy()) {
            return WrappedValue::wrappedNone(value->getType(), valueType);
        }
        wrappedValue->valueLambda = [constant]() {
            return constant;
        };
        wrappedValue->pointerValueLambda = [constant]() {
            return new llvm::GlobalVariable(
                *WrappedValue::llvmModule.lock(),
                constant->getType(),
                true,
                llvm::GlobalValue::LinkageTypes::PrivateLinkage,
                constant
            );
        };
    // Value
    } else {
        wrappedValue->valueLambda = [value]() {
            return value;
        };
        wrappedValue->pointerValueLambda = [value, valueType]() {
            llvm::AllocaInst *allocaInst = WrappedValue::buildAlloca(value->getType(), "a_wrp");
            llvm::StoreInst *store = WrappedValue::builder.lock()->CreateStore(value, allocaInst);
            if (shared_ptr<ValueTypePtr> valueTypePtr = dynamic_pointer_cast<ValueTypePtr>(valueType))
                store->setVolatile(valueTypePtr->getIsVolatile());
            return allocaInst;
        };
    }

    return wrappedValue;
}

shared_ptr<WrappedValue> WrappedValue::wrappedPointerValue(llvm::Value *pointerValue, shared_ptr<ValueType> pointeeValueType) {
    shared_ptr<WrappedValue> wrappedValue = make_shared<WrappedValue>();

    llvm::Type *pointeeType = WrappedValue::llvmTypeForValueType(pointeeValueType, true);
    wrappedValue->type = pointeeType;
    wrappedValue->valueType = pointeeValueType;

    wrappedValue->valueLambda = [pointeeType, pointerValue, pointeeValueType]() {
        llvm::LoadInst *load = WrappedValue::builder.lock()->CreateLoad(pointeeType, pointerValue, format("ld_wrp-{}", string(pointerValue->getName())));
        if (pointeeValueType->isPtr())
            load->setVolatile(pointeeValueType->toPtr()->getIsVolatile());
        return load;
    };
    wrappedValue->pointerValueLambda = [pointerValue]() {
        return pointerValue;
    };

    return wrappedValue;
}

shared_ptr<WrappedValue> WrappedValue::wrappedUIntValue(llvm::Type *type, uint64_t value, shared_ptr<ValueType> valueType) {
    shared_ptr<WrappedValue> wrappedValue = make_shared<WrappedValue>();

    wrappedValue->valueLambda = [type, value]() {
        return llvm::ConstantInt::get(type, value, false);
    };
    wrappedValue->pointerValueLambda = [type, value]() {
        return llvm::ConstantInt::get(type, value, false);
    };

    wrappedValue->type = type;
    wrappedValue->valueType = valueType;

    return wrappedValue;
}

shared_ptr<WrappedValue> WrappedValue::wrappedNone(llvm::Type *type, shared_ptr<ValueType> valueType) {
    shared_ptr<WrappedValue> wrappedValue = make_shared<WrappedValue>();

    wrappedValue->valueLambda = [type]() {
        return llvm::UndefValue::get(type);
    };
    wrappedValue->pointerValueLambda = [type]() {
        return llvm::UndefValue::get(type);
    };

    wrappedValue->type = type;
    wrappedValue->valueType = valueType;

    return wrappedValue;
}

std::shared_ptr<WrappedValue> WrappedValue::wrappedBit(llvm::Value *value, llvm::Value *pointerValue, llvm::Value *bitIndexValue) {
    shared_ptr<WrappedValue> wrappedValue = make_shared<WrappedValue>();
    wrappedValue->isBitAccess = true;
    wrappedValue->bitAccessValue = value;
    wrappedValue->bitIndexValue = bitIndexValue;

    wrappedValue->valueLambda = [value, bitIndexValue]() {
        // Convert index into bitmask with the same bit-width as the source value
        llvm::Value *constantOne = llvm::ConstantInt::get(WrappedValue::llvmTypeForValueType(ValueTypeSimple::UINT, true), 1);
        llvm::Value *maskValue = WrappedValue::builder.lock()->CreateShl(constantOne, bitIndexValue, "", false, false);

        // Bitcast the source value into an integer of an equal width
        llvm::Value *bitcastValue = WrappedValue::builder.lock()->CreateZExtOrBitCast(value, maskValue->getType());

        // And the mask and the bitcast value
        llvm::Value *andValue = WrappedValue::builder.lock()->CreateAnd(bitcastValue, maskValue);

        // And finally determine if the mask = and result (which mean that the index bit is set)
        return WrappedValue::builder.lock()->CreateICmpEQ(andValue, maskValue);
    };

    wrappedValue->pointerValueLambda = [pointerValue]() {
        return pointerValue;
    };

    wrappedValue->type = WrappedValue::llvmTypeForValueType(ValueTypeSimple::BOOL, true);
    wrappedValue->valueType = ValueTypeSimple::BOOL;

    return wrappedValue;
}

llvm::Value *WrappedValue::getValue() const {
    return valueLambda();
}

llvm::Value *WrappedValue::getPointerValue() const {
    return pointerValueLambda();
}

llvm::GlobalVariable *WrappedValue::getGlobalValue() const {
    return llvm::dyn_cast<llvm::GlobalVariable>(getPointerValue());
}

llvm::Constant *WrappedValue::getConstantValue() const {
    return llvm::dyn_cast<llvm::Constant>(getValue());
}

optional<int> WrappedValue::getConstantInt() const {
    llvm::ConstantInt *constantIntValue = llvm::dyn_cast<llvm::ConstantInt>(getValue());
    if (constantIntValue == nullptr)
        return {};
    return constantIntValue->getSExtValue();
}

llvm::Value *WrappedValue::getBitAccessValue() const {
    return bitAccessValue;
}

llvm::Value *WrappedValue::getBitIndexValue() const {
    return bitIndexValue;
}

llvm::Type *WrappedValue::getType() const {
    return type;
}

llvm::ArrayType *WrappedValue::getArrayType() const {
    return llvm::dyn_cast<llvm::ArrayType>(type);
}

llvm::StructType *WrappedValue::getStructType() const {
    return llvm::dyn_cast<llvm::StructType>(type);
}

shared_ptr<ValueType> WrappedValue::getValueType() const {
    return valueType;
}

bool WrappedValue::isArray() const {
    return valueType->isData();
}

bool WrappedValue::isPtr() const {
    return valueType->isPtr() || valueType->getKind() == ValueTypeKind::A;
}

bool WrappedValue::isBlobStruct() const {
    return valueType->isBlob();
}

bool WrappedValue::isEnumStruct() const {
    return valueType->isEnum() || valueType->isEnumField();
}

bool WrappedValue::isProtoStruct() const {
    return valueType->isProto();
}

bool WrappedValue::isBit() const {
    return isBitAccess;
}

// MARK: - Private
weak_ptr<llvm::Module> WrappedValue::llvmModule;
weak_ptr<llvm::IRBuilder<>> WrappedValue::builder;
function<llvm::Type *(shared_ptr<ValueType>, bool)> WrappedValue::llvmTypeForValueType;
function<llvm::AllocaInst *(llvm::Type*, string)> WrappedValue::buildAlloca;