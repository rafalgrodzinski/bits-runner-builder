#include "ValueTypePtr.h"

using namespace std;

// MARK: - Public

ValueTypePtr::ValueTypePtr(
    shared_ptr<ValueType> pointeeValueType,
    bool isVolatile,
    shared_ptr<Location> location
):
ValueType(ValueTypeKind::PTR, location),
pointeeValueType(pointeeValueType),
isVolatile(isVolatile) { }

shared_ptr<ValueType> ValueTypePtr::getPointeeValueType() const {
    return pointeeValueType;
}

bool ValueTypePtr::getIsVolatile() const {
    return isVolatile;
}

void ValueTypePtr::setLocation(std::shared_ptr<Location> location) {
    if (this->location == nullptr)
        this->location = location;

    if (this->pointeeValueType != nullptr)
        this->pointeeValueType->setLocation(location);
}

void ValueTypePtr::setModuleName(const string &moduleName) {
    if (pointeeValueType != nullptr)
        pointeeValueType->setModuleName(moduleName);
}

bool ValueTypePtr::isEqual(shared_ptr<ValueType> other) const {
    // Check if types match
    shared_ptr<ValueTypePtr> otherValueTypePtr = other->toPtr();
    if (otherValueTypePtr == nullptr)
        return false;

    // Both can be null
    if (pointeeValueType == nullptr)
        return otherValueTypePtr->getPointeeValueType() == nullptr;

    // Otherwise they both must be non-null
    if (pointeeValueType == nullptr || otherValueTypePtr->getPointeeValueType() == nullptr)
        return false;

    // And equal
    return pointeeValueType->isEqual(otherValueTypePtr->getPointeeValueType());
}

shared_ptr<ValueType> ValueTypePtr::clone() const {
    return make_shared<ValueTypePtr>(*this);
}