#ifndef PATTERN_H
#define PATTERN_H

#include <memory>

class Expression;
class Location;
class ValueType;

enum class PatternKind {
    VALUE_TYPE,
    EXPRESSION
};

class Pattern {
    friend class Analyzer;

public:
    Pattern(std::shared_ptr<ValueType> valueType, std::shared_ptr<Location> location);
    Pattern(std::shared_ptr<Expression> expression, std::shared_ptr<Location> location);

    PatternKind getKind();
    void setModuleName(const std::string &moduleName);
    std::shared_ptr<Location> getLocation() const;
    std::shared_ptr<ValueType> getValueType() const;
    std::shared_ptr<Expression> getExpression() const;

private:
    PatternKind kind;
    std::shared_ptr<Location> location;
    std::shared_ptr<ValueType> valueType;
    std::shared_ptr<Expression> expression;
};

#endif
