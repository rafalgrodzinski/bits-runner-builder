#include "ValueTypeData.h"

#include "Parser/Expression/Expression.h"
#include "Parser/Expression/ExpressionLiteral.h"

using namespace std;

// MARK: - Public

ValueTypeData::ValueTypeData(
    shared_ptr<ValueType> elementValueType,
    shared_ptr<Expression> countExpression,
    shared_ptr<Location> location
):
ValueType(ValueTypeKind::DATA, location),
elementValueType(elementValueType),
countExpression(countExpression) { }

shared_ptr<ValueType> ValueTypeData::getElementValueType() const {
    return elementValueType;
}

shared_ptr<Expression> ValueTypeData::getCountExpression() const {
    return countExpression;
}

void ValueTypeData::setModuleName(const string &moduleName) {
    if (elementValueType != nullptr)
        elementValueType->setModuleName(moduleName);
}

bool ValueTypeData::isEqual(shared_ptr<ValueType> other) const {
    // Check if types match
    shared_ptr<ValueTypeData> otherValueTypeData = other->toData();
    if (otherValueTypeData == nullptr)
        return false;

    // Both element types can be null
    if (elementValueType == nullptr)
        return otherValueTypeData->getElementValueType() == nullptr;

    // Otherwise they must be equal
    if (!elementValueType->isEqual(otherValueTypeData->getElementValueType()))
        return false;

    // Both may have count unspecified
    if (countExpression == nullptr)
        return otherValueTypeData->getCountExpression() == nullptr;

    // If they both use integer literal, then it has to match
    shared_ptr<ExpressionLiteral> thisCountExpression = dynamic_pointer_cast<ExpressionLiteral>(countExpression);
    shared_ptr<ExpressionLiteral> otherCountExpression = dynamic_pointer_cast<ExpressionLiteral>(otherValueTypeData->getCountExpression());
    if (thisCountExpression != nullptr && otherCountExpression != nullptr)
        return thisCountExpression->getUIntValue() == otherCountExpression->getUIntValue();

    // Otherwise let module builder figure this out
    return true;
}

shared_ptr<ValueType> ValueTypeData::clone() const {
    return make_shared<ValueTypeData>(*this);
}