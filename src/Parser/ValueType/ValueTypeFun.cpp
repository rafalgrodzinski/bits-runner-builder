#include "ValueTypeFun.h"

#include "Parser/SymbolName.h"

using namespace std;

// MARK: - Public

ValueTypeFun::ValueTypeFun(
    const vector<shared_ptr<ValueType>> &argumentValueTypes,
    shared_ptr<ValueType> returnValueType,
    shared_ptr<Location> location
):
ValueType(ValueTypeKind::FUN, location), argumentValueTypes(argumentValueTypes), returnValueType(returnValueType) { }

vector<shared_ptr<ValueType>> ValueTypeFun::getArgumentValueTypes() const {
    return argumentValueTypes;
}

shared_ptr<ValueType> ValueTypeFun::getReturnValueType() const {
    return returnValueType;
}

void ValueTypeFun::setModuleName(const string &moduleName) {
    for (shared_ptr<ValueType> valueType : argumentValueTypes)
        valueType->setModuleName(moduleName);

    returnValueType->setModuleName(moduleName);
}

bool ValueTypeFun::isEqual(shared_ptr<ValueType> other) const {
    // Check if types match
    shared_ptr<ValueTypeFun> otherValueTypeFun = other->toFun();
    if (otherValueTypeFun == nullptr)
        return false;

    // Does arguments count match?
    if (argumentValueTypes.size() != otherValueTypeFun->getArgumentValueTypes().size())
        return false;

    // Do argument types match?
    for (int i = 0; i < argumentValueTypes.size(); i++) {
        if (!argumentValueTypes.at(i)->isEqual(otherValueTypeFun->getArgumentValueTypes().at(i)))
            return false;
    }

    // do the return types match?
    if (!returnValueType->isEqual(otherValueTypeFun->getReturnValueType()))
        return false;

    return true;
}

shared_ptr<ValueType> ValueTypeFun::clone() const {
    return make_shared<ValueTypeFun>(*this);
}
