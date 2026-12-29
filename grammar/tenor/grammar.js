/**
 * Tree-sitter grammar of Tenor, for highlighting, text objects and indentation in tine.
 *
 * It follows the language closely enough to name things right (declarations, types, calls), and it
 * accepts more than the compiler: checking the program is the job of tenor-lsp. Build it with
 * `tenorc --build driver -- grammar`.
 */

const PREC = {
  assign: 1,
  ternary: 2,
  or: 3,
  xor: 4,
  and: 5,
  bitor: 6,
  bitxor: 7,
  bitand: 8,
  equality: 9,
  relational: 10,
  instanceof: 10,
  shift: 11,
  additive: 12,
  multiplicative: 13,
  unary: 14,
  cast: 15,
  postfix: 16,
  call: 17,
  member: 18,
};

const commaSep1 = (rule) => seq(rule, repeat(seq(',', rule)));
const commaSep = (rule) => optional(commaSep1(rule));

module.exports = grammar({
  name: 'tenor',

  extras: ($) => [/\s/, $.line_comment, $.block_comment],

  word: ($) => $.identifier,

  supertypes: ($) => [$._expression, $._statement, $._type],

  conflicts: ($) => [
    [$._name_word, $._primary, $.code_block],
    [$._name_word, $._primary],
    [$._name_word, $.code_block],
    [$._name_word, $.annotation_arguments],
    [$._type_variable, $._simple_type],
    [$._name_word, $.scoped_type],
    [$._name_word, $.modifiers],
    [$._name_word, $.constructor_declaration],
    [$._name_word, $.region_statement],
    [$._name_word, $._simple_type],
    [$._name_word, $.generic_type],
    [$._name_word, $._simple_type, $.scoped_type],
    [$.field_declaration, $.local_variable_declaration],
    [$.tuple_element, $.tuple_variable],
    [$.modifiers, $.synchronized_statement],
    [$._class_member, $._statement],
    [$.field_access, $.class_literal],
    [$._simple_type, $.scoped_type],
    [$._simple_type, $.generic_type],
  ],

  rules: {
    program: ($) => repeat($._top_level),

    _top_level: ($) => choice(
      $.package_declaration,
      $.import_declaration,
      $._declaration,
      $._statement,
    ),

    // ------------------------------------------------------------------ lexical

    identifier: (_) => /[\p{L}_$][\p{L}\p{N}_$]*/u,

    // Words that are keywords only in one place, and names everywhere else.
    _name_word: ($) => choice($.identifier, alias(choice('record', 'region', 'code', 'type', 'domain', 'alias', 'permits', 'sealed'), $.identifier), $.template_insertion),

    line_comment: (_) => token(seq('//', /[^\n]*/)),

    block_comment: (_) => token(seq('/*', /[^*]*\*+([^/*][^*]*\*+)*/, '/')),

    decimal_literal: (_) => token(/[0-9][0-9_]*/),
    hex_literal: (_) => token(/0[xX][0-9A-Fa-f_]+/),
    binary_literal: (_) => token(/0[bB][01_]+/),
    float_literal: (_) => token(choice(
      /[0-9][0-9_]*\.[0-9][0-9_]*([eE][+-]?[0-9_]+)?[fFdD]?/,
      /[0-9][0-9_]*[eE][+-]?[0-9_]+[fFdD]?/,
      /[0-9][0-9_]*[fFdD]/,
    )),

    escape_sequence: (_) => token.immediate(seq('\\', choice(/u\{[0-9A-Fa-f]+\}/, /u[0-9A-Fa-f]{4}/, /./))),

    string_literal: ($) => seq(
      '"',
      repeat(choice(token.immediate(prec(1, /[^"\\\n]+/)), $.escape_sequence)),
      '"',
    ),

    text_block: (_) => token(seq('"""', /([^"]|"[^"]|""[^"])*/, '"""')),

    character_literal: (_) => token(seq("'", choice(/[^'\\\n]/, /\\(u\{[0-9A-Fa-f]+\}|u[0-9A-Fa-f]{4}|.)/), "'")),

    true: (_) => 'true',
    false: (_) => 'false',
    none: (_) => 'None',
    this: (_) => 'this',
    super: (_) => 'super',

    // ------------------------------------------------------------------ declarations

    package_declaration: ($) => seq('package', $._name, ';'),

    import_declaration: ($) => seq('import', optional('static'), $._name, optional(seq('.', '*')), ';'),

    _name: ($) => choice($.identifier, $.scoped_identifier),

    scoped_identifier: ($) => seq(field('scope', $._name), '.', field('name', $.identifier)),

    _declaration: ($) => choice(
      $.class_declaration,
      $.interface_declaration,
      $.annotation_type_declaration,
      $.struct_declaration,
      $.enum_declaration,
      $.record_declaration,
      $.alias_declaration,
      $.type_alias_declaration,
    ),

    modifiers: ($) => repeat1(choice(
      $.annotation,
      'public', 'private', 'protected', 'static', 'final', 'abstract', 'sealed', 'non-sealed',
      'readonly', 'volatile', 'native', 'synchronized', 'inline', 'default', 'transient', 'strictfp',
    )),

    annotation: ($) => prec.right(seq('@', field('name', $._name), optional($.annotation_arguments))),

    annotation_arguments: ($) => seq('(', commaSep(choice($._expression, seq($.identifier, '=', $._expression))), ')'),

    type_parameters: ($) => seq('<', commaSep1($.type_parameter), '>'),

    type_parameter: ($) => choice($._type_variable, $.const_parameter),

    // "<const uint64 SIZE>": a value parameter of the type.
    const_parameter: ($) => seq('const', field('type', $._type), field('name', $.identifier)),

    _type_variable: ($) => seq(
      field('name', alias($.identifier, $.type_identifier)),
      optional(choice(
        seq(':', $._type_bound),
        seq('extends', $._type_bound),
      )),
    ),

    _type_bound: ($) => seq($._type, repeat(seq('&', $._type))),

    superclass: ($) => seq('extends', commaSep1($._type)),
    super_interfaces: ($) => seq('implements', commaSep1($._type)),
    permits: ($) => seq('permits', commaSep1($._type)),

    class_declaration: ($) => seq(
      optional($.modifiers),
      'class',
      field('name', alias($.identifier, $.type_identifier)),
      optional(field('type_parameters', $.type_parameters)),
      optional($.superclass),
      optional($.super_interfaces),
      optional($.permits),
      field('body', $.class_body),
    ),

    struct_declaration: ($) => seq(
      optional($.modifiers),
      'struct',
      field('name', alias($.identifier, $.type_identifier)),
      optional(field('type_parameters', $.type_parameters)),
      optional($.super_interfaces),
      field('body', $.class_body),
    ),

    interface_declaration: ($) => seq(
      optional($.modifiers),
      'interface',
      field('name', alias($.identifier, $.type_identifier)),
      optional(field('type_parameters', $.type_parameters)),
      optional(alias($.superclass, $.extends_interfaces)),
      optional($.permits),
      field('body', $.class_body),
    ),

    annotation_type_declaration: ($) => seq(
      optional($.modifiers),
      '@interface',
      field('name', alias($.identifier, $.type_identifier)),
      field('body', $.class_body),
    ),

    record_declaration: ($) => seq(
      optional($.modifiers),
      'record',
      field('name', alias($.identifier, $.type_identifier)),
      optional(field('type_parameters', $.type_parameters)),
      field('parameters', $.formal_parameters),
      optional($.super_interfaces),
      field('body', $.class_body),
    ),

    enum_declaration: ($) => seq(
      optional($.modifiers),
      'enum',
      field('name', alias($.identifier, $.type_identifier)),
      optional($.super_interfaces),
      field('body', $.enum_body),
    ),

    enum_body: ($) => seq(
      '{',
      commaSep($.enum_constant),
      optional(','),
      optional(seq(';', repeat($._class_member))),
      '}',
    ),

    enum_constant: ($) => seq(
      optional($.modifiers),
      field('name', $.identifier),
      optional(field('arguments', $.argument_list)),
      optional(field('body', $.class_body)),
    ),

    alias_declaration: ($) => seq(
      optional($.modifiers),
      'alias',
      field('name', alias($.identifier, $.type_identifier)),
      optional(field('type_parameters', $.type_parameters)),
      '=',
      field('type', $._type),
      ';',
    ),

    // "type cents = int32;": a domain type.
    type_alias_declaration: ($) => seq(
      optional($.modifiers),
      choice('type', 'domain'),
      field('name', alias($.identifier, $.type_identifier)),
      '=',
      field('type', $._type),
      ';',
    ),

    class_body: ($) => seq('{', repeat($._class_member), '}'),

    _class_member: ($) => choice(
      $.field_declaration,
      $.method_declaration,
      $.constructor_declaration,
      $._declaration,
      $.static_initializer,
      $.block,
      ';',
    ),

    static_initializer: ($) => seq('static', $.block),

    field_declaration: ($) => seq(
      optional($.modifiers),
      field('type', $._type),
      commaSep1($.variable_declarator),
      ';',
    ),

    variable_declarator: ($) => seq(
      field('name', $._name_word),
      optional(seq('=', field('value', $._initializer))),
    ),

    _initializer: ($) => choice($._expression, $.array_initializer),

    array_initializer: ($) => seq('{', commaSep($._initializer), optional(','), '}'),

    method_declaration: ($) => seq(
      optional($.modifiers),
      optional(field('type_parameters', $.type_parameters)),
      field('type', choice($._type, $.void_type, $.tuple_type)),
      field('name', $._name_word),
      field('parameters', $.formal_parameters),
      optional($.throws),
      optional(seq('default', field('default', $._expression))),
      choice(field('body', $.block), ';'),
    ),

    constructor_declaration: ($) => seq(
      optional($.modifiers),
      optional(field('type_parameters', $.type_parameters)),
      field('name', $.identifier),
      field('parameters', $.formal_parameters),
      optional($.throws),
      field('body', $.block),
    ),

    // "(boolean found, uint64 at)": the results of a method with several results.
    tuple_type: ($) => seq('(', commaSep1($.tuple_element), ')'),

    tuple_element: ($) => seq(field('type', $._type), optional(field('name', $.identifier))),

    formal_parameters: ($) => seq('(', commaSep($.formal_parameter), ')'),

    formal_parameter: ($) => seq(
      optional($.modifiers),
      field('type', $._type),
      optional('...'),
      field('name', $._name_word),
    ),

    throws: ($) => seq('throws', commaSep1($._type)),

    // ------------------------------------------------------------------ types

    _type: ($) => choice($._simple_type, $.array_type),

    _simple_type: ($) => choice(
      $.primitive_type,
      alias($.identifier, $.type_identifier),
      $.scoped_type,
      $.generic_type,
    ),

    // Plain strings, not a regex: they must be keywords for the identifier rule (see "word").
    primitive_type: (_) => choice(
      'boolean', 'char', 'byte', 'short', 'int', 'long', 'float', 'double', 'bf16',
      ...[4, 8, 16, 32, 64].flatMap((n) => ['int' + n, 'uint' + n, 'fp' + n]),
    ),

    void_type: (_) => 'void',

    scoped_type: ($) => seq(
      field('scope', choice(alias($.identifier, $.type_identifier), $.scoped_type, $.generic_type)),
      '.',
      field('name', alias($.identifier, $.type_identifier)),
    ),

    generic_type: ($) => prec.dynamic(1, seq(
      choice(alias($.identifier, $.type_identifier), $.scoped_type),
      $.type_arguments,
    )),

    type_arguments: ($) => seq('<', commaSep(choice($._type, $.decimal_literal, $.wildcard)), '>'),

    wildcard: ($) => seq('?', optional(seq(choice('extends', 'super'), $._type))),

    array_type: ($) => seq(field('element', $._type), choice($.dimensions, $.fixed_dimensions)),

    // "int64[SIZE]": an array whose length is part of the type.
    fixed_dimensions: ($) => prec.right(repeat1(seq('[', $._expression, ']'))),

    dimensions: (_) => prec.right(repeat1(seq('[', ']'))),

    // ------------------------------------------------------------------ statements

    _statement: ($) => choice(
      $.block,
      $.local_variable_declaration,
      $.tuple_declaration,
      $.tuple_assignment,
      $.expression_statement,
      $.if_statement,
      $.while_statement,
      $.do_statement,
      $.for_statement,
      $.enhanced_for_statement,
      $.switch_statement,
      $.try_statement,
      $.return_statement,
      $.throw_statement,
      $.break_statement,
      $.continue_statement,
      $.synchronized_statement,
      $.unsafe_statement,
      $.region_statement,
      $.labeled_statement,
      ';',
    ),

    block: ($) => seq('{', repeat(choice($._statement, $._declaration)), '}'),

    local_variable_declaration: ($) => seq(
      optional($.modifiers),
      field('type', $._type),
      commaSep1($.variable_declarator),
      ';',
    ),

    // "(boolean found, uint64 at) = s.indexOf(x);"
    tuple_declaration: ($) => seq(
      '(',
      commaSep1($.tuple_variable),
      ')',
      '=',
      field('value', $._expression),
      ';',
    ),

    tuple_variable: ($) => seq(optional('final'), field('type', $._type), field('name', $.identifier)),

    // "(a, b) = f();"
    tuple_assignment: ($) => seq(
      '(',
      commaSep1($._expression),
      ')',
      '=',
      field('value', $._expression),
      ';',
    ),

    expression_statement: ($) => seq($._expression, ';'),

    if_statement: ($) => prec.right(seq(
      'if',
      field('condition', $.parenthesized_expression),
      field('consequence', $._statement),
      optional(seq('else', field('alternative', $._statement))),
    )),

    while_statement: ($) => seq('while', field('condition', $.parenthesized_expression), field('body', $._statement)),

    do_statement: ($) => seq('do', field('body', $._statement), 'while', field('condition', $.parenthesized_expression), ';'),

    for_statement: ($) => seq(
      'for',
      '(',
      choice(
        field('init', $.local_variable_declaration),
        seq(commaSep(field('init', $._expression)), ';'),
      ),
      optional(field('condition', $._expression)),
      ';',
      commaSep(field('update', $._expression)),
      ')',
      field('body', $._statement),
    ),

    enhanced_for_statement: ($) => seq(
      'for',
      '(',
      optional($.modifiers),
      field('type', $._type),
      field('name', $.identifier),
      ':',
      field('value', $._expression),
      ')',
      field('body', $._statement),
    ),

    switch_statement: ($) => seq('switch', field('condition', $.parenthesized_expression), field('body', $.switch_block)),

    switch_block: ($) => seq('{', repeat(choice($.switch_label, $._statement)), '}'),

    switch_label: ($) => choice(
      seq('case', commaSep1($._expression), choice(':', '->')),
      seq('default', choice(':', '->')),
    ),

    try_statement: ($) => seq(
      'try',
      optional($.resource_specification),
      field('body', $.block),
      repeat($.catch_clause),
      optional($.finally_clause),
    ),

    resource_specification: ($) => seq('(', $.resource, repeat(seq(';', $.resource)), optional(';'), ')'),

    resource: ($) => choice(
      seq(optional($.modifiers), field('type', $._type), field('name', $.identifier), '=', field('value', $._expression)),
      $._expression,
    ),

    catch_clause: ($) => seq('catch', '(', optional($.modifiers), $.catch_type, field('name', $.identifier), ')', field('body', $.block)),

    catch_type: ($) => seq($._type, repeat(seq('|', $._type))),

    finally_clause: ($) => seq('finally', $.block),

    return_statement: ($) => seq('return', commaSep($._expression), ';'),

    throw_statement: ($) => seq('throw', $._expression, ';'),

    break_statement: ($) => seq('break', optional($.identifier), ';'),

    continue_statement: ($) => seq('continue', optional($.identifier), ';'),

    synchronized_statement: ($) => seq('synchronized', $.parenthesized_expression, field('body', $.block)),

    unsafe_statement: ($) => seq('unsafe', field('body', $.block)),

    // "region (work, 8192) { ... }": an arena.
    region_statement: ($) => seq('region', '(', field('name', $.identifier), optional(seq(',', $._expression)), ')', field('body', $.block)),

    // "buildLines(region batch, 20)": passes an arena.
    region_reference: ($) => prec(1, seq('region', $.identifier)),

    labeled_statement: ($) => seq($.identifier, ':', $._statement),

    // ------------------------------------------------------------------ expressions

    _expression: ($) => choice(
      $.assignment_expression,
      $.binary_expression,
      $.instanceof_expression,
      $.ternary_expression,
      $.unary_expression,
      $.update_expression,
      $.cast_expression,
      $._primary,
    ),

    _primary: ($) => choice(
      $._literal,
      $._name_word,
      $.region_reference,
      $.this,
      $.super,
      $.parenthesized_expression,
      $.object_creation_expression,
      $.array_creation_expression,
      $.array_literal,
      $.field_access,
      $.array_access,
      $.method_invocation,
      $.method_reference,
      $.class_literal,
      $.code_block,
      $.template_insertion,
    ),

    _literal: ($) => choice(
      $.decimal_literal,
      $.hex_literal,
      $.binary_literal,
      $.float_literal,
      $.string_literal,
      $.text_block,
      $.character_literal,
      $.true,
      $.false,
      $.none,
    ),

    parenthesized_expression: ($) => seq('(', $._expression, ')'),

    assignment_expression: ($) => prec.right(PREC.assign, seq(
      field('left', choice($._name_word, $.field_access, $.array_access)),
      field('operator', choice('=', '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=', '<<=', '>>=', '>>>=')),
      field('right', choice($._expression, $.array_initializer)),
    )),

    binary_expression: ($) => choice(
      ...[
        ['or', PREC.or], ['||', PREC.or],
        ['xor', PREC.xor],
        ['and', PREC.and], ['&&', PREC.and],
        ['|', PREC.bitor],
        ['^', PREC.bitxor],
        ['&', PREC.bitand],
        ['==', PREC.equality], ['!=', PREC.equality],
        ['<', PREC.relational], ['<=', PREC.relational], ['>', PREC.relational], ['>=', PREC.relational],
        ['<<', PREC.shift], ['>>', PREC.shift], ['>>>', PREC.shift],
        ['+', PREC.additive], ['-', PREC.additive],
        ['*', PREC.multiplicative], ['/', PREC.multiplicative], ['%', PREC.multiplicative],
      ].map(([op, p]) => prec.left(p, seq(
        field('left', $._expression),
        field('operator', op),
        field('right', $._expression),
      ))),
    ),

    instanceof_expression: ($) => prec(PREC.instanceof, seq(
      field('left', $._expression),
      'instanceof',
      field('right', $._type),
      optional(field('name', $.identifier)),
    )),

    ternary_expression: ($) => prec.right(PREC.ternary, seq(
      field('condition', $._expression),
      '?',
      field('consequence', $._expression),
      ':',
      field('alternative', $._expression),
    )),

    unary_expression: ($) => prec.left(PREC.unary, seq(
      field('operator', choice('not', '!', '-', '+', '~')),
      field('operand', $._expression),
    )),

    update_expression: ($) => prec.left(PREC.postfix, choice(
      seq($._expression, choice('++', '--')),
      seq(choice('++', '--'), $._expression),
    )),

    cast_expression: ($) => prec(PREC.cast, seq(
      '(',
      field('type', $._type),
      ')',
      field('value', $._expression),
    )),

    // "new<heap> T()", "new<region(work)> int32[n]".
    allocation: ($) => seq('<', commaSep1(choice($.identifier, seq(alias('region', $.identifier), '(', $.identifier, ')'))), '>'),

    object_creation_expression: ($) => prec.right(seq(
      'new',
      optional($.allocation),
      field('type', $._simple_type),
      field('arguments', $.argument_list),
      optional(field('body', $.class_body)),
    )),

    array_creation_expression: ($) => prec.right(seq(
      'new',
      optional($.allocation),
      field('type', $._simple_type),
      choice(
        seq(repeat1($.dimensions_expr), optional($.dimensions)),
        // One "[]" only: "new T[] [a, b]" would otherwise read "[a" as a second dimension.
        seq(alias($._empty_dimension, $.dimensions), field('value', choice($.array_initializer, $.array_literal))),
      ),
    )),

    _empty_dimension: (_) => seq('[', ']'),

    dimensions_expr: ($) => seq('[', $._expression, ']'),

    // "[1, 2, 3]"
    array_literal: ($) => seq('[', commaSep($._expression), optional(','), ']'),

    field_access: ($) => prec(PREC.member, seq(
      field('object', choice($._primary, $.generic_type, $.primitive_type)),
      '.',
      field('field', choice($._name_word, $.this, $.super, alias('class', $.identifier))),
    )),

    array_access: ($) => prec(PREC.member, seq(field('array', $._primary), '[', field('index', $._expression), ']')),

    method_invocation: ($) => prec(PREC.call, seq(
      optional(seq(field('object', choice($._primary, $.generic_type, $.primitive_type)), '.')),
      optional($.type_arguments),
      field('name', choice($._name_word, $.this, $.super)),
      field('arguments', $.argument_list),
    )),

    argument_list: ($) => seq('(', commaSep($._expression), ')'),

    method_reference: ($) => seq(choice($._primary, $._type), '::', choice($.identifier, 'new')),

    class_literal: ($) => prec(PREC.member, seq(choice($._simple_type, $.primitive_type, $.void_type), '.', 'class')),

    // Code generation of build programs: "code { ... }" and "$(x)" inside it.
    code_block: ($) => seq('code', '{', repeat(choice($._statement, $._class_member, $.template_insertion)), '}'),

    template_insertion: ($) => seq('$', '(', $._expression, ')'),
  },
});
