; Symbols of a Tenor file (symbol picker without a language server).

(class_declaration name: (type_identifier) @name) @definition.class
(struct_declaration name: (type_identifier) @name) @definition.struct
(interface_declaration name: (type_identifier) @name) @definition.interface
(record_declaration name: (type_identifier) @name) @definition.class
(enum_declaration name: (type_identifier) @name) @definition.enum
(annotation_type_declaration name: (type_identifier) @name) @definition.interface
(method_declaration name: (identifier) @name) @definition.method
(constructor_declaration name: (identifier) @name) @definition.constructor
(field_declaration (variable_declarator name: (identifier) @name)) @definition.field
(enum_constant name: (identifier) @name) @definition.constant
(type_alias_declaration name: (type_identifier) @name) @definition.type
