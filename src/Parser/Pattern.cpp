#include "Pattern.h"

#include "Parser/Expression/Expression.h"
#include "Parser/ValueType/ValueType.h"

using namespace std;

Pattern::Pattern(shared_ptr<ValueType> valueType, shared_ptr<Location> location):
kind(PatternKind::VALUE_TYPE), location(location), valueType(valueType) { }

Pattern::Pattern(shared_ptr<Expression> expression, std::shared_ptr<Location> location):
kind(PatternKind::EXPRESSION), location(location), expression(expression) { }

PatternKind Pattern::getKind() {
    return kind;
}

void Pattern::setModuleName(const string &moduleName) {
    switch (kind) {
        case PatternKind::VALUE_TYPE:
            valueType->setModuleName(moduleName);
            break;
    }
}

std::shared_ptr<Location> Pattern::getLocation() const {
    return location;
}

shared_ptr<ValueType> Pattern::getValueType() const {
    return valueType;
}

std::shared_ptr<Expression> Pattern::getExpression() const {
    return expression;
}
