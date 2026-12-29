#include "StatementAssignment.h"

using namespace std;

// MARK: - Public

StatementAssignment::StatementAssignment(
    shared_ptr<ExpressionChained> expressionChained,
    shared_ptr<Expression> valueExpression,
    shared_ptr<Location> location
):
Statement(StatementKind::ASSIGNMENT, location), expressionChained(expressionChained), valueExpression(valueExpression) { }

shared_ptr<ExpressionChained> StatementAssignment::getExpressionChained() const {
    return expressionChained;
}

shared_ptr<Expression> StatementAssignment::getValueExpression() const {
    return valueExpression;
}
