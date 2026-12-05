# BRC Language Reference

## Overview
Bits Runner Code (BRC) borrows a lot of concepts and syntax from C, but in an altered way. The idea is to use familiar code style in a simplified way, avoiding usage of unnecessary fluff to make the code simpler and shorter, while preventing unambigouity.

Semicolons are not placed at the end of statements, but instead they delimit blocks, such as body of a function or a loop. There are no curly brackets for blocks. Round brackets `()` are also not ncessary in most of the cases, for example when defining a function or evaluating a condition, but are required for function calls. New lines also play important role and may be required or invalid, depending on the context.

Single equal sign `=` denotes comparion and instead left arrow `<-` is used as an assignment symbol.

Source code is grouped into named modules, each module can be composed of number of files. There is no header file. Symbols visible in other modules have to be prefixed with `@`.

## Language Elements
- [Comments](Reference.md#comments) (`//`, `/* */`)
- [Literals](Reference.md#literals) (`123`, `0xa2`, `0b0101`, `3.14`, `"Hello"`, `'!'`, `true`, `false`)
- [Operators](Reference.md#operators) (`+`, `-`, `*`, `/`, `%`, `<-`, `<`, `<=`, `>`, `>=`, `=`, `!=`, `<->`)
- [Logical Operators](Reference.md#logical-operators) (`or`, `xor`, `and`, `not`)
- [Bitwise Operators](Reference.md#bitwise-operators) (`&?`, `|`, `^`, `&`, `<<`, `>>`, `~`)
- [Simple Variables](Reference.md#simple-variables) (`u8`, `u16`, `u32`, `u64`, `s8`, `s16`, `s32`, `s64`, `f32`, `f64`, `a`, `ptr`, `data`, `blob`)
- [Boxed](Reference.md#boxed) (`boxed<T>`)
- [Data](Reference.md#data) (`data<>`)
- [Blob](Reference.md#blob) (`blob<>`)
- [Enum](Reference.md#enum) (`enum<>`)
- [Proto](Reference.md#proto) (`proto<>`)
- [Pointers](Reference.md#pointers) (`ptr<>`)
- [Functions](Reference.md#functions) (`fun`)
- [Raw Functions](Reference.md#raw-functions) (`raw`)
- [Conditional Expressions](Reference.md#conditional-expressions) (`if`, `else`)
- [Match Expressions](Reference.md#match-expressions) (`match`, `else`)
- [Repeats](Reference.md#repeats) (`rep`)
- [Chaining](Reference.md#chaining) (`thing.sutff[5].something`)
- [Casts](Reference.md#casts) (`.u32`, `.data<u8>`)
- [Built-Ins](Reference.md#built-ins) (`.size`, `.count`, `.val`, `.vadr`, `.adr`)
- [Modules](Reference.md#modules) (`@module`, `@import`, `@`, `@extern`)
- [Namespaces](Reference.md#namespaces) (`::`)

## Comments
Like in C, comments can be specified using either `//`, which will run until the end of the line, or through `/* */` block. Unlike C, they can be also embeded inside of each other like `/* bla bla /* bla */ */`.
```rust
// this is a main function
main fun -> u32
  /*
    num1 <- 2 + 5
    /* num1 <- 4 * num1 */
    // num1 <- 5 * num1
  */
  ret 0
;

```

## Literals
**Number literals** can be specified as decimal, hexadecimal, and binary numbers. Digits can be separated by an '_' but it cannot be the first or the last character (otherwise it will get interpreted as an identifier).

```rust
// Valid examples:
1024
1_024
1.245

1_000.0

0xffa
0xffaa_42bb

0b1101
0b1010_0101

// Invalid examples:
_100
1000_.100
3.
3._14

0x_fa

0b10_
_0b1101
```

**Text literals** can be specified either as an implicitly zero terminated string, or as a single character. Strings are converted into arrays. Characters can be also backslash `\` escaped, just like in C.
```rust
// Examples
"Hello world"
"Hello world\0" // in this case, the final zero is not appended
'H'
'!'
'\n'

// Escape sequences
'\b' // backspace
'\n' // new line
'\t' // tab
'\\' // backslash
'\'' // single quotation mark
'\"' // double quotiation mark
'\0' // 0 (as in integer 0)
```

**Boolean literals** are specified using `true` and `false` keywords. There is no implicit conversion from integer to boolean and vice-versa.

## Operators
All the standard operators, such as `+`, `-`, `*`, `/`, `%` are available. The biggest difference is that the assignment uses the left arrow `<-` and thus a comparison is done with a single equal sign `=`.
```rust
+ // addition
- // subtraction
* // multiplication
/ // division
% // division reminder
= // is equal
!= // is not equal
< // is less than
> // is greater
<= // is less than or equal
>= // is greater than or equal
<- // assignment
( ) // precedence
<-> // exchange values
```

## Logical Operators
There's a couple of standard logical operations that can be performed on bool values.
```rust
not // highest priority
and // lower priority
or, xor // lowest piority
```
`=` and `!=` can also be used on booleans, but they are effectively equivalent to `and` and `xor`.

## Bitwise Operators
Bitwise operators work just like in C. There are some additions though
```rust
~ // bitwise not, highest priority
<< // bit shift left
>> // bit shift right
& // bitwise and
| // bitwise or
^ // bitwise xor
&? // bitwise test, lowest priority (returns true if given bits are set)
```

## Simple Variables
Simple variables are specified by first providing the name and then the type. They can have an optional initializer. There are standard float and integer types available, but unlike in C, you have to be explicit about their size and signiness. On booleans you can only perform `=` and `!=` operations. There is no `void` type or an equivalent. Simple variables are implicitly zero (or false) initialized.
```rust
bytesInKilobyte u32 <- 1_024
pi f32 <- 3.14

u8 // unsigned integer, 8 bits
u16 // unsigned integer, 16 bits
u32 // unsigned integer, 32 bits
s8 // signed integer, 8 bits
s16 // signed integer, 16 bits
s32 // signed integer, 32 bits
f32 // floating point, 32 bits
f64 // floating point, 64 bits
bool // true or false
a // memory address, size depends on target architecture (hence not followed by a number)
```

## Boxed
BRC supports generics-like compile-time types through `boxed`. It is effectively equivalent to a C's union, but it is compile-time type checked. Boxed types can store either a simple variable or a pointer. They can be either direclty specialized, for example through `boxed<u32>` or `boxed<ptr<data<u8>>`, or through named type passed through a blob. Refer to samples/dyn_array for a further example.
```rust
Storage<T> blob
  value blob<T>
;

store blob<Storage, u32> <- {77}
```

## Data
Data is a composite of identical members and constant size (like an array in C). It has a built-in member `.count`, which is equivalent to the number of elements of the array. An array can be assigned to another array of the same type, which will create a shallow copy. If their sizes don't mach, only number of elements equivalent to the smaller array will be copied. If size is not specified, it will be inferred either from composite literal, other data variable, or a function call.
```rust
text <u32> <- "Hello, world!"
rep i u32, text[i] != '\0'
  printChar(text[i])
;

numbers <u32, 24> <- {..}
copiedNumbers <u32, 8> <- numbers // Only 8 values will be copied
```

## Blob
Blobs are composites of different field types (like structs in C). Before use, they need to be defined using the `blob` keyword. They can be instantiated using the composite literal `{ }` or by assigning each member `.member` individually. Assigning one blob to another will create its copy. There is no casting between different blob types. Blobs can contain other blobs, but you need to look out for circularily embedded blobs. This helps prevent a blobacalypse where `blob1` would contain `blob2` and `blob2` would contain `blob1` which would end up with infinite blobs. Using pointers is fine though.

Fields are private by default. To make them accessible outside prefix them with `@`.

Instances can be of loose `blob<>` or packed `blob_pack<>` kinds. They cannot be assigned to each other directly, but they can be cast to each other.

Blobs can implement a proto, which is indicated through `: proto1, proto` syntax. They can also define a named type through `BlobName<named1, named2>`, which then can be passed to a `boxed`. Each implemented field has to be marke as visible outside (public) using `@`.

```rust
user blob
  @ id u64
  @ name data<u8, 16>
;

u1 blob<user> <- {34, "Bob"}
u2 blob_pack<user> <- u1.blob_pack<user>
u2.name <- "Alice"
u2.id <- 35
```

## Enum
Enums carry both a tag and a payload value. The tag is an unsigned integer and can either be assigned automatically (auto-intcrementing from the previouse value, just like in C), or can be specified explicitly as a constant expression. If a payload is specified, it can be a `boxed` with either an explicit type or one specified through a named type, just like in blobs.
```rust
Result<T> enum
  Success boxed<T>
  SuccessWithoutValue
  Failure::Network boxed<u32>: 1 << 4
  Failure::Input: 1 << 5
  Failure::Resources: 1 << 6
;
```

## Proto
Protos allow for interface (or protocol) functionality. The idea is that a proto defines a contract (member variables and functions), which then is fulfilled by a blob. A pointer to that blob can be then used as an initializer to a proto.
```rust
Shape proto
  area fun -> u32
;

Square blob: Shape
  area fun -> u32
    ret [...]
  ;
;
```

## Pointers
Pointers, just like in C, allow for low-level data manipulation and passing. They have an associated type, which is essential when reading/writing pointee's value. Each variable has a built-in member `.adr`, which will provide a system-dependant (32bit or 64bit) memory address value of type `a`. That address then then be cast to a pointer with, giving us `someValue.adr.ptr<Type`, or we can get a pointer directly by doing `someValue.ptr<Type>` or even `someValue.ptr`. Pointers have `.val` built-in, which is equivalent to its pointee and `vadr`, which is the address of the thing it is pointing at. Don't confuse `.vadr` with `.adr`, as the later is the address of the pointer itself.

Address is stored as an `a` type. You can see that it's similar to `u16`, or `f64`, but doesn't have an associated size, because it's implicit for the given target. `a` can be cast into a `ptr<>` type. You can think of it as an address and a window to a given address.
```rust
a u32 <- 5
pA ptr<u32>
pA.vadr <- a.adr // now both a & pA.val indicate the same value
pA.val <- 6

// Use a to access elements of a struct
objAdr a <- obj.adr
a.ptr<u32> <- 0x66
(a + 4).ptr<data<u8>>.val[0] <- 'a'
(a + 4).ptr<data<u8>>.val[1] <- 'a'
(a + 4).ptr<data<u8>>.val[2] <- 'a'
```

## Functions
Functions in BRC work just like in C. You can specify an optional list of arguments and a return type.Colon should be omitted if there are no arguments. Arrow has to be on the same line as the return type. Calls require usage of round brackets. 
```rust
// Valid examples
main fun -> u32
  ret 0
;

addNums fun: num1 s32, s32 -> s32
  ret num1 + num2
;

addNums fun:
  num1 s32,
  num2 s32
  -> s32

  ret num1 + num2
;

addNums(5, 4)

logInUser fun: user User
  // do some internet stuff 📡
;

logInUser(bob)

explodeEverything fun
  // Do a boom! 💥
;

explodeEverything()

// Invalid examples
addNums num1 s32, num2 s32 -> s32
[..]

addNums: num1 s32
  ,num2 s32 -> s32
[..]

addNums: num1 s32, num2 s32 ->
  s32
[..]
```

## Raw Functions
A unique feature of BRC is a seamless use of inline assembly. Raw functions can be used just like normal functions, altoght there is a couple of limitations and they require so called constraints to be specified. It's the same as in gcc or clang, but they are specified as a single string instead of splitting them into input, output, and clobbers. Some more information can be found here . Intel syntax is used for the source.
```rust
rawAdd raw<"=r, r, r">: num1 u32, num2 u32 -> u32
    add $1, $2
    mov $0, $1
;

// later on
result u32 <- rawAdd(5, 4)
```

## Conditional Expressions
If-Else statement can be written on a single or multiple lines. It is an expression, which allows it to return values. If just an `if` is used, a value cannot be returned (since what will be returned if a condition is not met?). Single line version uses colons `:`, which are ommited in the multi-line version. Single and multi-line versions can be mixed together
```rust
isValid bool <- if count = 0: doForEmpty() else: doForCount(count)

if numer > 0
  doStuff(number)
else
  fatalError()
;

if featureFlag
  // Special case ⚰️
;

if hasCompleted: exit()

if processedElementsCount < 10
  print("Success)
else
  print("Failure")
  processFailure(processedElementsCount)
;

if firstCondition: doFirstThing()
else if secondCondition: doSecondThing()
else if anotherCase: doThis()
else: andThat()

if something
  doStuff
else: doSomethingElse()
```

## Match Expressions
Match expressions can be used determine actual enum field type of a given enum value type. They are akin to switch statements in C. Each enum field can have either an auto-incrementing tag or it can be explicitly stated using the `.tag` built-in.

```rust
Result<T> enum
  Success: 5
  Failure boxed<T>
;

result enum<Result, u32>

match result
  enum<Result, u32>::Success: doSomething()
  enum<Result, u32>::Failure
    handleFailure($0.val.u32)
  ;
else
  unexpectedResult()
;

match result: enum<Result, u32>::Success: doSomething else: handleFailure()
```

Enum fields can have associated values, but they need to be of a type `boxed`. Once matched, they can be accessed using the `.val` built-in.

`match` expression produces a value, but only if there is an `else` and each of the case expressions evaluate to a type that can be commonly implicitly cast.

## Repeats
C-style for, while, and do-while are all combined into a single `rep` loop. The format is `rep init-statement, pre-condition, post-condition, post-statement`. `init-statement` allows to setup a counter, pre-condition is evaluated before and post after each loop. `post-statement` is evaluated at the end of each loop. Each part is optional, but if you include post-condition, pre-condition must also be include. If you include `post-statement` then `init-statement` also has to be included. Body can be specified on the same line as the loop, in which case the final semicolon should be also included.

```rust
// infinite loop
rep:

// do things ten times
rep i u32 <- 0, i < 10, i <- i + 1
  doStuff(i)
;

// do things at least once
rep i u32 <- 0, true, i < someValue: doStuff(i)
```

## Chaining
Expressions and assignment statments can be chained, which allows for some complex logic to be created in a clearer way. This is Especially useful when dealing with pointers.

```rust
tree blob
    branches data<u64, 8>
;

forest blob
    name data<u64, 16>
    trees data<blob<tree>, 8>
;

niceOne blob<forest>
niceOne.name <- "Nice one!"
niceOne.trees[0].branches[0] <- 1
niceOne.trees[0].branches[1] <- 2
niceOne.trees[0].branches[2] <- 4

//

thing blob
  id u64
;

something blob<thing> <- { 7 }
pThing ptr<blob<thing>> <- { thing.adr }
pThing.val.id <- 8
```

## Modules
Each source file forms a part of a module and each module can be made out of multiple source files. `@module NAME` must be placed at the beginning of the file. If no `@module` is specified, then `@module main` is assumed.

Each module can export functionality using the `@` prefix. In order to use a different module it has to be imported with `@import` and then we can use its exported symbols by prefixing them with `@moduleName.`.

```
// app.brc
// @module main is assumed
@import console

// we need to export main so it's available to the OS
@ main fun -> u32
  @console::print("Hello, world!)
;


// console.brc
@module console

@ print fun: text data<u32, 32> 
  [..]
;
```

We can then build both of the sources together with `brb app.brc console.brc` which will produce object files `main.o` and `console.o`.

Symbols linked externally can be specified using `@extern`. For example, we we want to use something from the standard library we can use `@extern putchar fun: character u32 -> u32`, which can then be resolved by linker.

## Casts
It's possible to cast between simple and data types (as long as data types don't contain blobs). It is done by appending a chain expression equivalent to the desired type such as `.u8` or `.data<f32>`.

Type of composite literal is casts automatically (if allowed), so you can do something like `nums8 data<u8> <- {4, 7, 8}`. Size of the data will also be deducted from the number of elements. Explicit casting is required if  data is asigned to data, for example `nums32 data<u32> <- nums8.data<u32>` requires an explicit cast. data size modified through casting as well, for example `nums data<u32> <- otherNums<u32, 8>` will cause at most 8 values to be taken (if there is less than 8, the rest will be garbage).

```rust
  nums8 data<u8> <- {1, 2, 4, 8, 16}.data<u8, 2>
  nums32 data<s32> <- {7.15, 4, -8}
```

## Built-Ins
There is a couple of built-in members that can be accessible on all or some variables and/or types.
```rust
.bit[index] // Set individual bits directly
.size // Returns size in bytes of a simple, data, blob. Works on both instances and types
.count // Data types only: Number of elements in sized data types
.adr // Address of a given variable
.ptr // Get a pointer to the veriable
.val // Pointers only: returns the value that the pointer references
.vadr // Pointers only: address of the referenced value (not the poitner itself)
```

## Namespaces
Each module define it's own namespace. Module-internal symbols can be references with or without the namespace. Imported symbols have to always be referenced with a module namespace. There is no equivalent to a `using NAME` from C++.

```rust
// main.brc
@import Dummy

doMainThing fun
;

@ fun main -> u32
  @main::doMainThing()
  // or
  doMainThing()

  @Dummy::doDummyThing()

  ret 0
;
```

Global symbols can also have additional namespaces either for groupping or for static-linke functions:

```rust
Values::DEFAULT u32 <- 7

Dummy blob
  number u32
;

Dummy::new fun -> blob<Dummy>
  ret {Values::DEFAULT}.blob<Dummy>
;
```