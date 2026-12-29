; Highlights of Tenor. The last matching pattern wins, as in Helix: general rules come first.

(identifier) @variable

; Types

(type_identifier) @type
(primitive_type) @type.builtin
(void_type) @type.builtin

((type_identifier) @type.builtin
  (#any-of? @type.builtin "String" "Object"))

(type_parameter name: (type_identifier) @type.parameter)
(const_parameter name: (identifier) @constant)

; Names that look like constants or types

((identifier) @type
  (#match? @type "^[A-Z][a-z0-9]"))

((identifier) @constant
  (#match? @constant "^[A-Z][A-Z0-9_]+$"))

; Declarations

(method_declaration name: (identifier) @function.method)
(constructor_declaration name: (identifier) @constructor)
(formal_parameter name: (identifier) @variable.parameter)
(enum_constant name: (identifier) @type.enum.variant)
(field_declaration (variable_declarator name: (identifier) @variable.other.member))
(tuple_element name: (identifier) @variable.parameter)

; Uses

(field_access field: (identifier) @variable.other.member)
((field_access field: (identifier) @constant)
  (#match? @constant "^[A-Z][A-Z0-9_]+$"))
(method_invocation name: (identifier) @function.method)
(method_reference (identifier) @function.method .)
(object_creation_expression type: (type_identifier) @constructor)
(object_creation_expression type: (scoped_type name: (type_identifier) @constructor))
(object_creation_expression type: (generic_type (type_identifier) @constructor))

(annotation "@" @attribute name: (identifier) @attribute)
(annotation name: (scoped_identifier) @attribute)

(scoped_identifier scope: (identifier) @namespace)
(import_declaration (scoped_identifier name: (identifier) @type))
(package_declaration (_) @namespace)

(this) @variable.builtin
(super) @variable.builtin

; Literals

(string_literal) @string
(text_block) @string
(character_literal) @constant.character
(escape_sequence) @constant.character.escape
[(decimal_literal) (hex_literal) (binary_literal)] @constant.numeric.integer
(float_literal) @constant.numeric.float
[(true) (false)] @constant.builtin.boolean
(none) @constant.builtin

(line_comment) @comment
(block_comment) @comment
((block_comment) @comment.block.documentation
  (#match? @comment.block.documentation "^/[*][*][^*]"))

; Operators and punctuation

[
  "=" "+=" "-=" "*=" "/=" "%=" "&=" "|=" "^=" "<<=" ">>=" ">>>="
  "==" "!=" "<" "<=" ">" ">=" "+" "-" "*" "/" "%" "<<" ">>" ">>>"
  "&" "|" "^" "~" "!" "&&" "||" "++" "--" "?" "::" "->"
] @operator

["and" "or" "not" "xor" "instanceof"] @keyword.operator

["(" ")" "[" "]" "{" "}"] @punctuation.bracket
["," "." ";"] @punctuation.delimiter
(ternary_expression ":" @operator)

; Keywords

[
  "class" "interface" "@interface" "struct" "enum" "record" "alias" "type" "domain"
  "extends" "implements" "permits" "const"
] @keyword.storage.type

[
  "public" "private" "protected" "static" "final" "abstract" "sealed" "non-sealed"
  "readonly" "volatile" "native" "inline" "transient" "strictfp"
] @keyword.storage.modifier

(modifiers "synchronized" @keyword.storage.modifier)
(modifiers "default" @keyword.storage.modifier)

["if" "else" "switch" "case"] @keyword.control.conditional
(switch_label "default" @keyword.control.conditional)
["for" "while" "do" "break" "continue"] @keyword.control.repeat
["return"] @keyword.control.return
["try" "catch" "finally" "throw" "throws"] @keyword.control.exception
["import" "package"] @keyword.control.import

["new" "unsafe" "region" "code"] @keyword
(synchronized_statement "synchronized" @keyword)
(region_reference "region" @keyword)
(allocation (identifier) @keyword)
(template_insertion "$" @punctuation.special)
