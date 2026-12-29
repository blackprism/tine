; Textobjects of Tenor (mi / ma, ]f [f...), in the style of Helix's Java queries.

(method_declaration
  body: (_)? @function.inside) @function.around

(constructor_declaration
  body: (_) @function.inside) @function.around

(static_initializer
  (block) @function.inside) @function.around

[
  (class_declaration body: (_) @class.inside)
  (struct_declaration body: (_) @class.inside)
  (interface_declaration body: (_) @class.inside)
  (record_declaration body: (_) @class.inside)
  (enum_declaration body: (_) @class.inside)
  (annotation_type_declaration body: (_) @class.inside)
] @class.around

(formal_parameters
  ((_) @parameter.inside . ","? @parameter.around) @parameter.around)

(type_parameters
  ((_) @parameter.inside . ","? @parameter.around) @parameter.around)

(type_arguments
  ((_) @parameter.inside . ","? @parameter.around) @parameter.around)

(argument_list
  ((_) @parameter.inside . ","? @parameter.around) @parameter.around)

(tuple_type
  ((_) @parameter.inside . ","? @parameter.around) @parameter.around)

[
  (line_comment)
  (block_comment)
] @comment.inside

(line_comment)+ @comment.around

(block_comment) @comment.around

; A test: a method whose name starts with "test", or a static void run() of a *Test class.
(method_declaration
  name: (identifier) @_name
  (#match? @_name "^test")
  body: (_) @test.inside) @test.around

(array_initializer
  (_) @entry.around)

(array_literal
  (_) @entry.around)

(enum_body
  (enum_constant) @entry.around)
