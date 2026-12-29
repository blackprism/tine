; Scopes, definitions and references of Tenor (locals.scm, as Helix).

[
  (class_body)
  (enum_body)
  (method_declaration)
  (constructor_declaration)
  (static_initializer)
  (block)
  (for_statement)
  (enhanced_for_statement)
  (catch_clause)
  (try_statement)
  (switch_block)
] @local.scope

(formal_parameter
  name: (identifier) @local.definition.variable.parameter)

(local_variable_declaration
  (variable_declarator
    name: (identifier) @local.definition.variable))

(tuple_variable
  name: (identifier) @local.definition.variable)

(enhanced_for_statement
  name: (identifier) @local.definition.variable)

(catch_clause
  name: (identifier) @local.definition.variable)

(resource
  name: (identifier) @local.definition.variable)

(identifier) @local.reference
