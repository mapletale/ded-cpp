// Rules of syntax highlighting: a kind of word and a regular expression. The first rule that matches
// at a place wins. Only groups without capture may be used here.

// clang-format off
constexpr Rule kPythonRules[] = {
    {Syntax::comment,
     UR"re(#.*)re"},
    {Syntax::string,
     UR"re([rRbBfFuU]{0,2}(?:"""|\'\'\')(?:.*?(?:"""|\'\'\')|.*))re"},
    {Syntax::string,
     UR"re([rRbBfFuU]{0,2}"(?:[^"\\]|\\.)*"?)re"},
    {Syntax::string,
     UR"re([rRbBfFuU]{0,2}'(?:[^'\\]|\\.)*'?)re"},
    {Syntax::op,
     UR"re(@[\w.]+)re"},
    {Syntax::keyword,
     UR"re(\b(?:False|None|True|and|as|assert|async|await|break|class|continue|def|del|elif|else|ex)re"
     UR"re(cept|finally|for|from|global|if|import|in|is|lambda|nonlocal|not|or|pass|raise|return|tr)re"
     UR"re(y|while|with|yield|match|case)\b)re"},
    {Syntax::type,
     UR"re(\b(?:self|cls|int|str|float|bool|list|dict|set|tuple|bytes|object|type|len|print|range|o)re"
     UR"re(pen|super|isinstance|enumerate|zip|map|filter|sorted|min|max|sum|abs|any|all|Exception|V)re"
     UR"re(alueError|TypeError|KeyError|IndexError|OSError)\b)re"},
    {Syntax::number,
     UR"re(\b(?:0[xX][0-9a-fA-F_]+|0[bB][01_]+|\d[\d_]*\.?\d*(?:[eE][+-]?\d+)?)\b)re"},
};
constexpr Rule kShellRules[] = {
    {Syntax::comment,
     UR"re((?:^|(?<=\s))#.*)re"},
    {Syntax::string,
     UR"re("(?:[^"\\]|\\.)*"?)re"},
    {Syntax::string,
     UR"re('(?:[^'\\]|\\.)*'?)re"},
    {Syntax::op,
     UR"re(\$\{[^}]*\}|\$\w+|\$[@*#?$!0-9])re"},
    {Syntax::keyword,
     UR"re(\b(?:if|then|else|elif|fi|for|while|until|do|done|case|esac|in|function|return|local|exp)re"
     UR"re(ort|readonly|unset|shift|break|continue|exit|source|alias|select|time)\b)re"},
    {Syntax::type,
     UR"re(\b(?:echo|printf|cd|ls|cat|grep|sed|awk|test|read|set|eval|exec|trap|mkdir|rm|cp|mv|chmo)re"
     UR"re(d|chown|find|xargs|sudo)\b)re"},
    {Syntax::number,
     UR"re(\b(?:0[xX][0-9a-fA-F_]+|0[bB][01_]+|\d[\d_]*\.?\d*(?:[eE][+-]?\d+)?)\b)re"},
};
constexpr Rule kCRules[] = {
    {Syntax::comment,
     UR"re(//.*|/\*.*?(?:\*/|$))re"},
    {Syntax::tag,
     UR"re(^\s*#\s*\w+.*)re"},
    {Syntax::string,
     UR"re("(?:[^"\\]|\\.)*"?)re"},
    {Syntax::string,
     UR"re('(?:[^'\\]|\\.)*')re"},
    {Syntax::string,
     UR"re(`[^`]*`?)re"},
    {Syntax::keyword,
     UR"re(\b(?:if|else|for|while|do|switch|case|default|break|continue|return|goto|struct|union|en)re"
     UR"re(um|typedef|static|extern|const|volatile|inline|sizeof|class|public|private|protected|vir)re"
     UR"re(tual|override|namespace|using|template|typename|new|delete|this|throw|try|catch|finally|)re"
     UR"re(import|package|export|function|var|let|const|async|await|yield|interface|implements|exte)re"
     UR"re(nds|func|go|defer|chan|select|range|fn|impl|trait|mut|pub|use|mod|match|loop|where|crate)re"
     UR"re(|super|self|Self|true|false|null|nullptr|None|nil|undefined)\b)re"},
    {Syntax::type,
     UR"re(\b(?:void|int|char|short|long|float|double|bool|unsigned|signed|auto|size_t|uint8_t|int3)re"
     UR"re(2_t|int64_t|uint32_t|uint64_t|string|String|byte|rune|error|u8|u16|u32|u64|i8|i16|i32|i6)re"
     UR"re(4|f32|f64|usize|isize|str|Vec|Option|Result|boolean|number|any)\b)re"},
    {Syntax::number,
     UR"re(\b(?:0[xX][0-9a-fA-F_]+|0[bB][01_]+|\d[\d_]*\.?\d*(?:[eE][+-]?\d+)?)\b)re"},
};
constexpr Rule kJsonRules[] = {
    {Syntax::key,
     UR"re("(?:[^"\\]|\\.)*"(?=\s*:))re"},
    {Syntax::string,
     UR"re("(?:[^"\\]|\\.)*"?)re"},
    {Syntax::keyword,
     UR"re(\b(?:true|false|null)\b)re"},
    {Syntax::number,
     UR"re(-?\b(?:0[xX][0-9a-fA-F_]+|0[bB][01_]+|\d[\d_]*\.?\d*(?:[eE][+-]?\d+)?)\b)re"},
};
constexpr Rule kIniRules[] = {
    {Syntax::comment,
     UR"re(^\s*[#;].*)re"},
    {Syntax::tag,
     UR"re(^\s*\[[^\]]*\])re"},
    {Syntax::key,
     UR"re(^\s*(?=\S)[\w.\-\"' ]+?(?=\s*[=:]))re"},
    {Syntax::string,
     UR"re("(?:[^"\\]|\\.)*"?)re"},
    {Syntax::string,
     UR"re('(?:[^'\\]|\\.)*'?)re"},
    {Syntax::keyword,
     UR"re(\b(?:true|false|yes|no|on|off|null)\b)re"},
    {Syntax::number,
     UR"re(\b(?:0[xX][0-9a-fA-F_]+|0[bB][01_]+|\d[\d_]*\.?\d*(?:[eE][+-]?\d+)?)\b)re"},
};
constexpr Rule kYamlRules[] = {
    {Syntax::comment,
     UR"re((?:^|(?<=\s))#.*)re"},
    {Syntax::tag,
     UR"re(^---.*|^\.\.\..*)re"},
    {Syntax::key,
     UR"re(^\s*(?=\S)(?:-\s*(?=\S))?[\w.\-\"' ]+?(?=:(?:\s|$)))re"},
    {Syntax::string,
     UR"re("(?:[^"\\]|\\.)*"?)re"},
    {Syntax::string,
     UR"re('(?:[^'\\]|\\.)*'?)re"},
    {Syntax::keyword,
     UR"re(\b(?:true|false|yes|no|on|off|null)\b)re"},
    {Syntax::op,
     UR"re([&*][\w-]+)re"},
    {Syntax::number,
     UR"re(\b(?:0[xX][0-9a-fA-F_]+|0[bB][01_]+|\d[\d_]*\.?\d*(?:[eE][+-]?\d+)?)\b)re"},
};
constexpr Rule kMarkdownRules[] = {
    {Syntax::tag,
     UR"re(^\s{0,3}#{1,6}\s.*)re"},
    {Syntax::comment,
     UR"re(^\s{0,3}>.*)re"},
    {Syntax::string,
     UR"re(`[^`]+`|^\s*```.*)re"},
    {Syntax::keyword,
     UR"re(\*\*[^*]+\*\*|__[^_]+__)re"},
    {Syntax::type,
     UR"re((?<![\w*])\*[^*\s][^*]*\*(?!\w)|(?<![\w_])_[^_\s][^_]*_(?!\w))re"},
    {Syntax::key,
     UR"re(\[[^\]]*\]\([^)]*\)|<https?://[^>]+>)re"},
    {Syntax::op,
     UR"re(^\s*(?:[-*+]|\d+[.)])\s)re"},
};
constexpr Rule kHtmlRules[] = {
    {Syntax::comment,
     UR"re(<!--.*?(?:-->|$))re"},
    {Syntax::tag,
     UR"re(</?[\w:-]+|/?>)re"},
    {Syntax::key,
     UR"re(\b[\w:-]+(?==))re"},
    {Syntax::string,
     UR"re("(?:[^"\\]|\\.)*"?)re"},
    {Syntax::string,
     UR"re('(?:[^'\\]|\\.)*'?)re"},
    {Syntax::op,
     UR"re(&\w+;|&#\d+;)re"},
};
constexpr Rule kSqlRules[] = {
    {Syntax::comment,
     UR"re(--.*|/\*.*?(?:\*/|$))re"},
    {Syntax::string,
     UR"re('(?:[^'\\]|\\.)*'?)re"},
    {Syntax::string,
     UR"re("(?:[^"\\]|\\.)*"?)re"},
    {Syntax::keyword,
     UR"re((?i)\b(?:select|from|where|insert|into|values|update|set|delete|create|table|drop|alter|)re"
     UR"re(index|view|join|left|right|inner|outer|on|and|or|not|null|is|in|as|order|by|group|having)re"
     UR"re(|limit|offset|union|all|distinct|primary|key|foreign|references|default|begin|commit|rol)re"
     UR"re(lback|case|when|then|else|end|exists|like|between)\b)re"},
    {Syntax::type,
     UR"re((?i)\b(?:int|integer|bigint|text|varchar|char|boolean|date|timestamp|real|float|double|n)re"
     UR"re(umeric|serial|blob)\b)re"},
    {Syntax::number,
     UR"re(\b(?:0[xX][0-9a-fA-F_]+|0[bB][01_]+|\d[\d_]*\.?\d*(?:[eE][+-]?\d+)?)\b)re"},
};
// clang-format on
