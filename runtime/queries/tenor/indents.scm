; Indentation of Tenor (Helix semantics: @indent / @outdent, scope tail by default).

[
  (class_body)
  (enum_body)
  (block)
  (array_initializer)
  (array_literal)
  (argument_list)
  (formal_parameters)
  (tuple_type)
  (annotation_arguments)
  (resource_specification)
] @indent

[
  "}"
  ")"
  "]"
] @outdent

; A continued expression: the lines after the first one of a long expression.
(binary_expression) @indent
(ternary_expression) @indent
(method_invocation
  "." @indent
  (#set! "scope" "all"))

; Single statement after if/else/while/for without braces.
(if_statement
  consequence: (_) @indent
  (#not-kind-eq? @indent "block")
  (#set! "scope" "all"))
(if_statement
  alternative: (_) @indent
  (#not-kind-eq? @indent "block")
  (#not-kind-eq? @indent "if_statement")
  (#set! "scope" "all"))
(while_statement
  body: (_) @indent
  (#not-kind-eq? @indent "block")
  (#set! "scope" "all"))
(for_statement
  body: (_) @indent
  (#not-kind-eq? @indent "block")
  (#set! "scope" "all"))
(enhanced_for_statement
  body: (_) @indent
  (#not-kind-eq? @indent "block")
  (#set! "scope" "all"))

; switch: the labels one level in, their statements two (the grammar keeps both flat in the block).
(switch_block) @indent.always
(switch_block) @indent.always
(switch_block (switch_label) @outdent (#set! "scope" "all"))
(switch_block "}" @outdent.always)
(switch_block "}" @outdent.always)
