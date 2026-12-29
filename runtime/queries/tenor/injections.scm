; Comments get the comment grammar (TODO, FIXME, NOTE...); /** */ blocks stay comments.
([(line_comment) (block_comment)] @injection.content
 (#set! injection.language "comment"))
