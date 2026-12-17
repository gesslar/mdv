// Syntax highlighting of code blocks (src/Highlighter.*).
//
// highlightCode() turns a snippet into HTML spans coloured from the active
// content theme. The contract that matters most: it only ever *decorates* —
// the text a reader sees (and copies) is exactly the text that went in.

#include <QRegularExpression>

#include "ContentTheme.h"
#include "Highlighter.h"
#include "Markdown.h"
#include "TestSupport.h"
#include "TextMateRegex.h"
#include "UserGrammars.h"

using mdv::highlightCode;

namespace {

// What a browser would show for an HTML fragment: tags removed, entities
// decoded. (&amp; last, so "&amp;lt;" decodes to "&lt;", not "<".)
QString visibleText(QString html) {
  static const QRegularExpression tag(QStringLiteral("<[^>]*>"));
  html.remove(tag);
  html.replace(QLatin1String("&lt;"), QLatin1String("<"));
  html.replace(QLatin1String("&gt;"), QLatin1String(">"));
  html.replace(QLatin1String("&quot;"), QLatin1String("\""));
  html.replace(QLatin1String("&#39;"), QLatin1String("'"));
  html.replace(QLatin1String("&amp;"), QLatin1String("&"));
  return html;
}

// Load a theme made of exactly these colour keys as the active theme.
void useTheme(const QByteArray &colorsJson) {
  const QString path = mdvtest::writeFile(
      mdvtest::sandbox().path(), QStringLiteral("highlighter-theme.json"),
      "{\"name\":\"T\",\"type\":\"dark\",\"colors\":" + colorsJson + "}");
  QVERIFY(ContentTheme::active().loadFile(path));
}

// A theme whose "colors" are short names, for marked() to show.
void useShortNames() {
  useTheme("{\"syntax.keyword\":\"kw\",\"syntax.comment\":\"co\","
           "\"syntax.string\":\"st\",\"syntax.number\":\"nu\","
           "\"syntax.function\":\"fn\",\"syntax.variable\":\"va\","
           "\"syntax.type\":\"ty\",\"syntax.operator\":\"op\"}");
}

// "{kw:if} x" for a keyword followed by plain text.
QString marked(QString html) {
  static const QRegularExpression span(
      QStringLiteral("<span style=\"color:(\\w+)\">([^<]*)</span>"));
  return visibleText(html.replace(span, QStringLiteral("{\\1:\\2}")));
}

// Put a grammar in the user's folder. <body> is the inside of its JSON object,
// with ' for ".
void addGrammar(const QString &fileName, QString body) {
  body.replace(u'\'', u'"');
  mdvtest::writeFile(UserGrammars::dir(), fileName,
                     QByteArray("{" + body.toUtf8() + "}"));
  UserGrammars::refresh();
}

// For the injection tests: a host grammar with doc comments, whose own pattern
// marks @tags as variables, and an injection that marks them as keywords.
void addHost() {
  addGrammar(QStringLiteral("host.json"),
             QStringLiteral("'scopeName':'source.host','patterns':["
                            "{'begin':'/\\\\*\\\\*','end':'\\\\*/',"
                            "'name':'comment.block.documentation.host',"
                            "'patterns':[{'match':'@\\\\w+',"
                            "'name':'variable.other.host'}]},"
                            "{'begin':'//','end':'$',"
                            "'name':'comment.line.host'}]"));
}

// <selector> and the rest of the injection's JSON, inside its braces.
void addInjection(const QString &selector, const QString &extra = {}) {
  addGrammar(QStringLiteral("doc.json"),
             QStringLiteral("'scopeName':'doc.injection.host',"
                            "'injectionSelector':'%1',%2"
                            "'patterns':[{'match':'@\\\\w+',"
                            "'name':'keyword.tag'}]")
                 .arg(selector, extra));
}

QString hostLine(const QString &code) {
  return marked(highlightCode(code, QStringLiteral("host")));
}

}  // namespace

class TestHighlighter : public QObject {
  Q_OBJECT

private slots:
  void init() { mdvtest::resetState(); }

  void unknownLanguageIsEscapedButUncoloured() {
    QCOMPARE(highlightCode(QStringLiteral("a < b && c"),
                           QStringLiteral("nosuchlanguage")),
             QStringLiteral("a &lt; b &amp;&amp; c"));
    QCOMPARE(highlightCode(QStringLiteral("<b>"), QString()),
             QStringLiteral("&lt;b&gt;"));
    QCOMPARE(highlightCode(QStringLiteral("x"), QStringLiteral("   ")),
             QStringLiteral("x"));
  }

  // The core promise, across a spread of languages and awkward content:
  // highlighting changes how code looks, never what it says.
  void highlightingNeverChangesTheText_data() {
    QTest::addColumn<QString>("language");
    QTest::addColumn<QString>("code");

    QTest::newRow("cpp") << "cpp"
                         << "#include <vector>\n"
                            "template <typename T> // a < b && c > d\n"
                            "int main() { return \"<&>\"[0] != '\\''; }";
    QTest::newRow("python") << "python"
                            << "def f(x):\n"
                               "    \"\"\"doc & <string>\"\"\"\n"
                               "\n"
                               "    return x < 3 and x > 1  # trailing   ";
    QTest::newRow("bash") << "bash"
                          << "if [[ \"$a\" < \"$b\" && -n $c ]]; then\n"
                             "\techo \"<tab>\" >&2\nfi";
    QTest::newRow("javascript")
        << "javascript" << "const s = `a ${b < c} &amp; d`;\n// </script>";
    QTest::newRow("json") << "json"
                          << "{\n  \"k\": [1, 2.5, true, null, \"<&>\"]\n}";
    QTest::newRow("html") << "html"
                          << "<p class=\"x\">a &amp; b</p>\n<!-- c -->";
    QTest::newRow("markdown") << "markdown" << "# Title\n\n*em* and `code`\n";
    QTest::newRow("rust") << "rust"
                          << "fn main() { let v: Vec<&str> = vec![]; }";
    QTest::newRow("yaml") << "yaml" << "key: value\nlist:\n  - a\n  - b";
    QTest::newRow("blank lines kept") << "python" << "\n\nx = 1\n\n\ny = 2\n\n";
    QTest::newRow("only whitespace") << "cpp" << "   \n\t\n";
    QTest::newRow("empty") << "cpp" << "";
    QTest::newRow("unicode")
        << "python" << QString::fromUtf8("s = \"héllo 🇨🇦 wörld\"");
  }

  void highlightingNeverChangesTheText() {
    QFETCH(QString, language);
    QFETCH(QString, code);
    const QString html = highlightCode(code, language);
    QCOMPARE(visibleText(html), code);
    // Line structure is preserved one-for-one (the block is a <pre>).
    QCOMPARE(html.count(QLatin1Char('\n')), code.count(QLatin1Char('\n')));
  }

  // Fence labels people actually type, beyond the highlighter's own names.
  void commonLanguageLabelsAreRecognised_data() {
    QTest::addColumn<QString>("label");
    QTest::addColumn<QString>("code");

    QTest::newRow("cpp") << "cpp" << "int main() { return 0; }";
    QTest::newRow("c++") << "c++" << "int main() { return 0; }";
    QTest::newRow("python") << "python" << "def f():\n    return 1";
    QTest::newRow("py") << "py" << "def f():\n    return 1";
    QTest::newRow("javascript") << "javascript" << "const x = 1;";
    QTest::newRow("js") << "js" << "const x = 1;";
    QTest::newRow("ts") << "ts" << "const x: number = 1;";
    QTest::newRow("bash") << "bash" << "if true; then echo hi; fi";
    QTest::newRow("sh") << "sh" << "if true; then echo hi; fi";
    QTest::newRow("shell") << "shell" << "if true; then echo hi; fi";
    QTest::newRow("console") << "console" << "if true; then echo hi; fi";
    QTest::newRow("yaml") << "yaml" << "key: value";
    QTest::newRow("yml") << "yml" << "key: value";
    QTest::newRow("rs") << "rs" << "fn main() { let x = 1; }";
    QTest::newRow("rb") << "rb" << "def f\n  return 1\nend";
    QTest::newRow("kt") << "kt" << "fun main() { val x = 1 }";
    QTest::newRow("md") << "md" << "# Title\n\n**bold**";
    QTest::newRow("json") << "json" << "{\"a\": 1}";
    QTest::newRow("upper case") << "PYTHON" << "def f():\n    return 1";
    QTest::newRow("mixed case alias") << "Js" << "const x = 1;";
    QTest::newRow("padded") << "  python  " << "def f():\n    return 1";
  }

  void commonLanguageLabelsAreRecognised() {
    QFETCH(QString, label);
    QFETCH(QString, code);
    const QString html = highlightCode(code, label);
    QVERIFY2(html.contains(QStringLiteral("<span style=\"color:")),
             qPrintable(html));
    QCOMPARE(visibleText(html), code);
  }

  // Colours and weight/slant come from the active theme's syntax.* keys.
  void tokensTakeTheirColourAndStyleFromTheTheme() {
    useTheme("{\"syntax.keyword\":\"#112233\","
             "\"syntax.keyword.style\":\"bold italic\","
             "\"syntax.string\":\"#445566\","
             "\"syntax.comment\":\"#778899\","
             "\"syntax.comment.style\":\"italic\"}");
    const QString html =
        highlightCode(QStringLiteral("class A {}; auto s = \"hi\"; // note"),
                      QStringLiteral("cpp"));
    QVERIFY2(
        html.contains(QStringLiteral(
            "<span style=\"color:#112233;font-weight:bold;font-style:italic\">"
            "class</span>")),
        qPrintable(html));
    QVERIFY2(html.contains(QStringLiteral("<span style=\"color:#445566\">")),
             qPrintable(html));
    QVERIFY2(html.contains(QStringLiteral(
                 "<span style=\"color:#778899;font-style:italic\">")),
             qPrintable(html));
  }

  // A theme can add a finer-grained key; without it the token falls back to
  // the base palette entry rather than going uncoloured.
  void finerKeysFallBackToTheBasePalette() {
    const QString code = QStringLiteral("return 1;");

    useTheme("{\"syntax.keyword\":\"#111111\"}");
    QVERIFY2(highlightCode(code, QStringLiteral("cpp"))
                 .contains(QStringLiteral(
                     "<span style=\"color:#111111\">return</span>")),
             "control-flow should fall back to syntax.keyword");

    useTheme("{\"syntax.keyword\":\"#111111\","
             "\"syntax.controlflow\":\"#222222\"}");
    QVERIFY2(highlightCode(code, QStringLiteral("cpp"))
                 .contains(QStringLiteral(
                     "<span style=\"color:#222222\">return</span>")),
             "syntax.controlflow should win when the theme defines it");
  }

  // A theme with no syntax palette still renders code — just uncoloured.
  void themeWithoutSyntaxColoursLeavesCodePlain() {
    useTheme("{\"text.foreground\":\"#ffffff\"}");
    const QString code = QStringLiteral("int x = 1; // <c>");
    QCOMPARE(highlightCode(code, QStringLiteral("cpp")), code.toHtmlEscaped());
  }

  // Constructs that span lines keep their colouring on every line.
  void multiLineConstructsCarryAcrossLines() {
    useTheme("{\"syntax.comment\":\"#778899\"}");
    const QString html = highlightCode(
        QStringLiteral("/* first\n   second */ int x;"), QStringLiteral("cpp"));
    const QStringList lines = html.split(QLatin1Char('\n'));
    QCOMPARE(lines.size(), 2);
    QVERIFY2(lines[0].contains(QStringLiteral("color:#778899")),
             qPrintable(lines[0]));
    QVERIFY2(lines[1].contains(QStringLiteral("color:#778899")),
             qPrintable(lines[1]));
    // ...and the code after the comment closes is not comment-coloured.
    QVERIFY2(!lines[1].endsWith(QStringLiteral("int x;</span>")) ||
                 !lines[1].contains(QStringLiteral(
                     "<span style=\"color:#778899\">   second */ int x;")),
             qPrintable(lines[1]));
  }

  // === Languages the user adds (src/UserGrammars.*, src/TextMateGrammar.*) ==

  // The expressions in grammars are written for another engine than Qt's.
  void grammarExpressionsMeanWhatTheirAuthorsMeant_data() {
    QTest::addColumn<QString>("source");
    QTest::addColumn<QString>("text");
    QTest::addColumn<QString>("match");  // null: no match

    const QString none;
    QTest::newRow("hex digit") << R"(\h+)" << "xyz1Fq" << "1F";
    QTest::newRow("hex digit in a class") << R"([\h_]+)" << "xa_1z" << "a_1";
    QTest::newRow("not a hex digit") << R"(\H+)" << "12xyz" << "xyz";
    QTest::newRow("up to") << "^a{,2}" << "aaa" << "aa";
    QTest::newRow("range back to front") << "^a{3,1}" << "aaaa" << "aaa";
    QTest::newRow("literal brace") << "{a" << "x{a" << "{a";
    QTest::newRow("escaped brace") << R"(\{,2})" << "{,2}" << "{,2}";
    QTest::newRow("dot matches newline") << "(?m)a.b" << "a\nb" << "a\nb";
    QTest::newRow("dot doesn't") << "a.b" << "a\nb" << none;
    QTest::newRow("code point") << R"(\u0041)" << "xA" << "A";
    QTest::newRow("code points") << R"([\x{41 42}]+)" << "xABC" << "AB";
    QTest::newRow("property") << R"(\p{Alnum}+)" << "-a1-" << "a1";
    QTest::newRow("not a property") << R"(\p{^Alnum}+)" << "a--1" << "--";
    QTest::newRow("posix class") << "[[:alpha:]_]+" << "1a_b" << "a_b";
    QTest::newRow("class in a class") << "[a[bc]]+" << "xabcd" << "abc";
    QTest::newRow("negated class in a class") << "[a[^a-z]]+" << "ba1b" << "a1";
    QTest::newRow("intersection") << "[a-z&&[^aeiou]]+" << "aebcde" << "bcd";
    QTest::newRow("negated intersection") << "[^a-z&&[^x]]+" << "abx1c" << "x1";
    QTest::newRow("dash after a set") << R"([\w-.]+)" << " a-b.c " << "a-b.c";
    QTest::newRow("bracket first") << "[]a]+" << "x]a]" << "]a]";
    QTest::newRow("comment with syntax in it")
        << "(?x) a # {,2} [ (\n b" << "xab" << "ab";
    QTest::newRow("same name twice") << "(?<n>a)|(?<n>b)" << "xb" << "b";
    const QString twice = QStringLiteral(R"(^(?:(?<n>a)|(x)|(?<n>b))\k<n>)");
    QTest::newRow("repeated name, first") << twice << "aa" << "aa";
    QTest::newRow("repeated name, second") << twice << "bb" << "bb";
    QTest::newRow("repeated name, different text") << twice << "ab" << none;
    QTest::newRow("repeated name, in quotes")
        << R"(^(?:(?'n'a)|(?'n'b))\k'n')" << "bb" << "bb";
    QTest::newRow("repeated name, both matched")
        << R"(^(?<n>a)(?<n>b)\k<n>)" << "abb" << "abb";
    QTest::newRow("name with a dash")
        << R"((?<a-b>\d)x\g<a-b>\k<a-b>)" << "1x21" << "1x21";
    QTest::newRow("up to the end marker") << R"(/\*(?~\*/)\*/)" << "/* a */ */"
                                          << "/* a */";
  }

  void grammarExpressionsMeanWhatTheirAuthorsMeant() {
    QFETCH(QString, source);
    QFETCH(QString, text);
    QFETCH(QString, match);
    const TextMateRegex re(source);
    QVERIFY2(re.isValid(), qPrintable(TextMateRegex::translated(source)));
    const auto m = re.expression(true, true).match(text);
    QCOMPARE(m.hasMatch(), !match.isNull());
    if(m.hasMatch()) QCOMPARE(m.captured(0), match);
  }

  void anExpressionWithNoEquivalentIsInvalidRatherThanWrong() {
    QVERIFY(!TextMateRegex(QStringLiteral("[abc")).isValid());
    QVERIFY(!TextMateRegex(QStringLiteral("(?<=a+)b")).isValid());
    QVERIFY(!TextMateRegex(QStringLiteral("a\\")).isValid());
  }

  void aGrammarColorsItsLanguage_data() {
    QTest::addColumn<QString>("grammar");  // ' stands for "
    QTest::addColumn<QString>("code");
    QTest::addColumn<QString>("expected");

    const QString word =
        R"({'match':'\\b(if|else)\\b','name':'keyword.control.toy'})";
    const QString number = R"({'match':'\\d+','name':'constant.numeric.toy'})";

    QTest::newRow("match") << "'patterns':[" + word + "," + number + "]"
                           << "if x 12" << "{kw:if} x {nu:12}";
    QTest::newRow("across lines")
        << R"('patterns':[{'begin':'/\\*','end':'\\*/','name':'comment.b'}])"
        << "a /* b\nc */ d" << "a {co:/* b}\n{co:c */} d";
    QTest::newRow("never closed")
        << R"('patterns':[{'begin':'/\\*','end':'\\*/','name':'comment.b'}])"
        << "a /* b\n\nc" << "a {co:/* b}\n\n{co:c}";
    QTest::newRow("content apart from its ends")
        << "'patterns':[{'begin':'<','end':'>','name':'keyword.x',"
           "'contentName':'string.y','patterns':[" +
               number + "]}]"
        << "<a 1>" << "{kw:<}{st:a }{nu:1}{kw:>}";
    QTest::newRow("captures")
        << R"('patterns':[{'match':'(\\w+)(\\()(\\w+)\\)','captures':{
            '1':{'name':'entity.name.function.t'},
            '3':{'name':'variable.t'}}}])"
        << "f(x)" << "{fn:f}({va:x})";
    QTest::newRow("capture inside a capture")
        << R"('patterns':[{'match':'(a(b)c)d','captures':{
            '1':{'name':'string.t'},'2':{'name':'variable.t'}}}])"
        << "abcd" << "{st:a}{va:b}{st:c}d";
    QTest::newRow("capture with patterns")
        << "'patterns':[{'match':'#(.*)$','captures':{'1':{'patterns':[" +
               number + "]}}}]"
        << "#a 1 b" << "#a {nu:1} b";
    QTest::newRow("capture reaching past the match")
        << "'patterns':[{'match':'(?=(ab))a','captures':{'1':{'patterns':["
           "{'match':'.','name':'keyword.t'}]}}}]"
        << "abc" << "{kw:a}bc";
    QTest::newRow("plain capture reaching past the match")
        << "'patterns':[{'match':'(?=(ab))a','captures':{'1':{"
           "'name':'keyword.t'}}}]"
        << "abc" << "{kw:a}bc";
    QTest::newRow("end quotes the beginning")
        << R"('patterns':[{'begin':'<<(\\w+)','end':'^\\1$',
            'name':'string.t'}])"
        << "<<EOT\nEOS\nEOT\nx" << "{st:<<EOT}\n{st:EOS}\n{st:EOT}\nx";
    QTest::newRow("while")
        << R"('patterns':[{'begin':'^>','while':'^>','name':'string.t'}])"
        << "> a\n> b\nc" << "{st:> a}\n{st:> b}\nc";
    QTest::newRow("includes itself")
        << R"('patterns':[{'include':'#p'},{'include':'#n'}],'repository':{
            'p':{'begin':'\\(','end':'\\)','patterns':[{'include':'$self'}]},
            'n':{'match':'\\d','name':'constant.numeric.t'}})"
        << "(1(2)3" << "({nu:1}({nu:2}){nu:3}";
    QTest::newRow("straight after the beginning")
        << R"('patterns':[{'begin':'=','end':'$','patterns':[
            {'match':'\\Ga','name':'keyword.t'}]}])"
        << "=aa\na" << "={kw:a}a\na";
    QTest::newRow("starts afresh inside a string")
        << R"('patterns':[{'begin':'`','end':'`','name':'string.t','patterns':[
            {'begin':'\\$\\{','end':'\\}','name':'meta.embedded.t'}]}])"
        << "`a${b}c`" << "{st:`a}${b}{st:c`}";
    QTest::newRow("the missing and the broken are left out")
        << "'patterns':[{'include':'#gone'},{'include':'source.gone'},"
           "{'match':'(?<=a+)1','name':'string.t'},"
           "{'begin':'2','end':'(','name':'string.t'}," +
               number + "]"
        << "a1 2" << "a{nu:1} {nu:2}";
  }

  void aGrammarColorsItsLanguage() {
    QFETCH(QString, grammar);
    QFETCH(QString, code);
    QFETCH(QString, expected);
    useShortNames();
    addGrammar(QStringLiteral("toy.tmLanguage.json"),
               QStringLiteral("'scopeName':'source.toy',") + grammar);
    const QString html = highlightCode(code, QStringLiteral("toy"));
    QCOMPARE(marked(html), expected);
    QCOMPARE(visibleText(html), code);
  }

  // Rules that match nothing at all are legal, and could go on for ever.
  void aGrammarCanNotHangTheApp_data() {
    QTest::addColumn<QString>("patterns");
    QTest::newRow("empty match") << "{'match':'','name':'string.t'}";
    QTest::newRow("empty begin and end")
        << "{'begin':'(?=a)','end':'(?=a)','name':'string.t'}";
    QTest::newRow("begins inside itself")
        << "{'begin':'(?=a)','end':'z','patterns':[{'include':'$self'}]}";
    QTest::newRow("two that begin each other")
        << "{'begin':'(?=a)','end':'(?=a)','patterns':[{'begin':'(?=a)',"
           "'end':'(?=a)','patterns':[{'include':'$self'}]}]}";
    QTest::newRow("two that begin each other and never end")
        << "{'include':'#a'}],'repository':{"
           "'a':{'begin':'(?=a)','end':'z','patterns':[{'include':'#b'}]},"
           "'b':{'begin':'(?=a)','end':'z','patterns':[{'include':'#a'}]}},"
           "'unused':[";
    QTest::newRow("captures that multiply")
        << "{'match':'((((a+))))','captures':{"
           "'1':{'patterns':[{'include':'$self'}]},"
           "'2':{'patterns':[{'include':'$self'}]},"
           "'3':{'patterns':[{'include':'$self'}]},"
           "'4':{'patterns':[{'include':'$self'}]}}}";
    QTest::newRow("a capture sent back to itself")
        << "{'match':'a+','captures':{'0':{'patterns':[{'include':'$self'}]}}}";
  }

  void aGrammarCanNotHangTheApp() {
    QFETCH(QString, patterns);
    addGrammar(QStringLiteral("toy.json"),
               "'scopeName':'source.toy','patterns':[" + patterns + "]");
    const QString code = QStringLiteral("aaa bbb\naaa\n");
    QCOMPARE(visibleText(highlightCode(code, QStringLiteral("toy"))), code);
  }

  void aGrammarAnswersToItsNamesAndAliases() {
    useShortNames();
    addGrammar(QStringLiteral("toy.tmLanguage.json"),
               QStringLiteral("'scopeName':'source.toy','name':'PlayThing',"
                              "'aliases':['plaything2'],'fileTypes':['ty'],"
                              "'patterns':[{'match':'a','name':'keyword.t'}]"));
    for(const char *label : {"toy", "TOY", "plaything", "plaything2", "ty"})
      QCOMPARE(marked(highlightCode(QStringLiteral("a"),
                                    QString::fromLatin1(label))),
               QStringLiteral("{kw:a}"));
    QCOMPARE(marked(highlightCode(QStringLiteral("a"), QStringLiteral("to"))),
             QStringLiteral("a"));
  }

  // By name a user's grammar replaces a built-in language. A file extension is
  // not enough: LPC files end in .c, but a block labeled "c" is still C.
  void aGrammarReplacesABuiltInLanguageOnlyByName() {
    useShortNames();
    const QString body =
        QStringLiteral("'scopeName':'source.mine','fileTypes':['c'],"
                       "'patterns':[{'match':'zz','name':'keyword.t'}]");
    const QString code = QStringLiteral("zz");
    addGrammar(QStringLiteral("mine.json"), body);
    QCOMPARE(marked(highlightCode(code, QStringLiteral("c"))), code);
    addGrammar(QStringLiteral("python.json"), body);
    QCOMPARE(marked(highlightCode(code, QStringLiteral("python"))),
             QStringLiteral("{kw:zz}"));
  }

  void oneGrammarCanUseAnother() {
    useShortNames();
    addGrammar(QStringLiteral("outer.json"),
               QStringLiteral("'scopeName':'source.outer','patterns':["
                              "{'begin':'<','end':'>','patterns':["
                              "{'include':'source.inner'}]},"
                              "{'include':'source.inner#n'}]"));
    addGrammar(QStringLiteral("inner.json"),
               QStringLiteral("'scopeName':'source.inner','patterns':["
                              "{'match':'a','name':'keyword.t'}],"
                              "'repository':{'n':{'match':'1',"
                              "'name':'constant.numeric.t'}}"));
    QCOMPARE(marked(highlightCode(QStringLiteral("a1<a1>"),
                                  QStringLiteral("outer"))),
             QStringLiteral("a{nu:1}<{kw:a}1>"));
  }

  // --- Injections: grammars that add to others -------------------------

  void anInjectionAddsWhereItsSelectorMatches_data() {
    QTest::addColumn<QString>("selector");
    QTest::addColumn<QString>("extra");
    QTest::addColumn<QString>("code");
    QTest::addColumn<QString>("expected");
    const QString doc = QStringLiteral("/** @param */ @param");
    // "L:" puts it before the comment's own pattern, which it then beats.
    QTest::newRow("L: wins") << "L:comment.block.documentation" << "" << doc
                             << "{co:/** }{kw:@param}{co: */} @param";
    // Without it, the grammar's own pattern matches first.
    QTest::newRow("no prefix loses")
        << "comment.block.documentation" << "" << doc
        << "{co:/** }{va:@param}{co: */} @param";
    QTest::newRow("R: loses") << "R:comment.block.documentation" << "" << doc
                              << "{co:/** }{va:@param}{co: */} @param";
    // Where nothing else matches, it adds what is missing.
    QTest::newRow("adds to a plain comment")
        << "comment.line" << "" << "// @param"
        << "{co:// }{kw:@param}";
    QTest::newRow("outside its scope, nothing")
        << "L:comment.block.documentation" << "" << "@param"
        << "@param";
    QTest::newRow("several, separated by commas")
        << "string, comment.line" << "" << "// @param"
        << "{co:// }{kw:@param}";
    QTest::newRow("a part after - is left out")
        << "comment - comment.line" << "" << "// @param" << "{co:// @param}";
    QTest::newRow("scopes in order, outside in")
        << "source.host comment.line" << "" << "// @param"
        << "{co:// }{kw:@param}";
    QTest::newRow("in the wrong order, nothing")
        << "comment.line source.host" << "" << "// @param"
        << "{co:// @param}";
    // Shiki's injectTo: only the grammars it names.
    QTest::newRow("injectTo names this one")
        << "comment.line" << "'injectTo':['source.host']," << "// @param"
        << "{co:// }{kw:@param}";
    QTest::newRow("injectTo names another")
        << "comment.line" << "'injectTo':['source.other']," << "// @param"
        << "{co:// @param}";
    QTest::newRow("groups aren't read")
        << "(comment.line)" << "" << "// @param" << "{co:// @param}";
    // The whole selector goes, or a part inside the group would be read as
    // a selector of its own.
    QTest::newRow("a group with commas isn't read at all")
        << "source.host - (string, comment.line, meta)" << "" << "// @param"
        << "{co:// @param}";
    // Any part that matches and is marked "L:" puts it first.
    QTest::newRow("L: on a later part that matches")
        << "comment, L:comment.block.documentation" << "" << "/** @param */"
        << "{co:/** }{kw:@param}{co: */}";
  }

  void anInjectionAddsWhereItsSelectorMatches() {
    QFETCH(QString, selector);
    QFETCH(QString, extra);
    QFETCH(QString, code);
    QFETCH(QString, expected);
    useShortNames();
    addHost();
    addInjection(selector, extra);
    QCOMPARE(hostLine(code), expected);
  }

  // "injections" inside a grammar work the same way, whether an entry holds
  // patterns or is a rule itself.
  void aGrammarsOwnInjectionsWork_data() {
    QTest::addColumn<QString>("injection");
    QTest::addColumn<QString>("code");
    QTest::addColumn<QString>("expected");
    QTest::newRow("patterns")
        << "{'patterns':[{'match':'TODO','name':'keyword.todo'}]}"
        << "// a TODO TODO" << "{co:// a }{kw:TODO}{co: }{kw:TODO}";
    QTest::newRow("a match rule")
        << "{'match':'TODO','name':'keyword.todo'}" << "// a TODO TODO"
        << "{co:// a }{kw:TODO}{co: }{kw:TODO}";
    // A begin rule keeps its begin: what is inside it needs the "<" first.
    QTest::newRow("a begin rule")
        << "{'begin':'<','end':'>','patterns':[{'match':'TODO',"
           "'name':'keyword.todo'}]}"
        << "// TODO <TODO>" << "{co:// TODO <}{kw:TODO}{co:>}";
  }

  void aGrammarsOwnInjectionsWork() {
    QFETCH(QString, injection);
    QFETCH(QString, code);
    QFETCH(QString, expected);
    useShortNames();
    addGrammar(QStringLiteral("host.json"),
               QStringLiteral("'scopeName':'source.host','patterns':["
                              "{'begin':'//','end':'$',"
                              "'name':'comment.line.host'}],"
                              "'injections':{'L:comment.line':%1}")
                   .arg(injection));
    QCOMPARE(hostLine(code), expected);
  }

  // A grammar that adds to others is no language of its own: its file name
  // labels nothing.
  void anInjectionAnswersToNoLabel() {
    useShortNames();
    addHost();
    addInjection(QStringLiteral("comment.line"));
    QCOMPARE(
        marked(highlightCode(QStringLiteral("@param"), QStringLiteral("doc"))),
        QStringLiteral("@param"));
    QCOMPARE(hostLine(QStringLiteral("// @param")),
             QStringLiteral("{co:// }{kw:@param}"));
  }

  // A begin/while rule added inside a begin/end one, the shape of a doc
  // comment grammar: it runs while lines start with "*", and what it includes
  // from the host is read inside it.
  void anInjectedRuleCanSpanLinesAndUseTheHost() {
    useShortNames();
    addGrammar(QStringLiteral("host.json"),
               QStringLiteral("'scopeName':'source.host','patterns':["
                              "{'begin':'/\\\\*\\\\*','end':'\\\\*/',"
                              "'name':'comment.block.documentation.host'},"
                              "{'include':'#number'}],"
                              "'repository':{'number':{'match':'\\\\d+',"
                              "'name':'constant.numeric.host'}}"));
    addGrammar(
        QStringLiteral("doc.json"),
        QStringLiteral("'scopeName':'doc.injection.host',"
                       "'injectionSelector':'L:comment.block."
                       "documentation','patterns':[{'begin':"
                       "'(?<=/\\\\*\\\\*)$','while':'^\\\\s*\\\\*(?!/)',"
                       "'patterns':[{'include':'source.host#number'}]}]"));
    QCOMPARE(hostLine(QStringLiteral("/**\n * 42\n */ 7")),
             QStringLiteral("{co:/**}\n{co: * }{nu:42}\n{co: */} {nu:7}"));
  }

  void theOlderXmlFormWorksToo() {
    useShortNames();
    mdvtest::writeFile(
        UserGrammars::dir(), QStringLiteral("toy.tmLanguage"),
        "<?xml version='1.0' encoding='UTF-8'?>\n"
        "<!DOCTYPE plist PUBLIC '-//Apple Computer//DTD PLIST 1.0//EN' "
        "'http://www.apple.com/DTDs/PropertyList-1.0.dtd'>\n"
        "<plist version='1.0'><dict><key>scopeName</key>"
        "<string>source.toy</string><key>patterns</key><array><dict>"
        "<key>match</key><string>&lt;a</string><key>name</key>"
        "<string>keyword.t</string></dict></array></dict></plist>");
    UserGrammars::refresh();
    const QString html =
        highlightCode(QStringLiteral("b<a"), QStringLiteral("toy"));
    QCOMPARE(visibleText(html), QStringLiteral("b<a"));
    QCOMPARE(marked(html), QStringLiteral("b{kw:<a}"));
  }

  void aFileThatIsNotAGrammarIsSkippedAndSaysWhy_data() {
    QTest::addColumn<QByteArray>("content");
    QTest::addColumn<QString>("reason");
    QTest::newRow("not JSON") << QByteArray("{oops") << "skipping 'bad.json'";
    QTest::newRow("something else") << QByteArray("{}") << "scopeName";
    QTest::newRow("cut-off XML")
        << QByteArray("<plist><dict>") << "skipping 'bad.json'";
  }

  void aFileThatIsNotAGrammarIsSkippedAndSaysWhy() {
    QFETCH(QByteArray, content);
    QFETCH(QString, reason);
    useShortNames();
    mdvtest::writeFile(UserGrammars::dir(), QStringLiteral("bad.json"),
                       content);
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(reason));
    addGrammar(QStringLiteral("good.json"),
               QStringLiteral("'scopeName':'source.g','patterns':["
                              "{'match':'a','name':'keyword.t'}]"));
    QCOMPARE(marked(highlightCode(QStringLiteral("a"), QStringLiteral("good"))),
             QStringLiteral("{kw:a}"));
  }

  // Dropping a file in the folder is all it takes: the next time a document is
  // drawn, it is there. Same for removing it.
  void aNewGrammarIsSeenTheNextTimeADocumentIsDrawn() {
    useShortNames();
    const QString document = QStringLiteral("```toy\na\n```\n");
    QVERIFY(!mdv::renderMarkdown(document).html.contains(
        QLatin1String("color:kw")));
    const QString path =
        mdvtest::writeFile(UserGrammars::dir(), QStringLiteral("toy.json"),
                           R"({"scopeName":"source.toy","patterns":[)"
                           R"({"match":"a","name":"keyword.t"}]})");
    QVERIFY(
        mdv::renderMarkdown(document).html.contains(QLatin1String("color:kw")));
    QVERIFY(QFile::remove(path));
    QVERIFY(!mdv::renderMarkdown(document).html.contains(
        QLatin1String("color:kw")));
  }

  // A complete grammar, from
  // https://github.com/gesslar/lpc-language-tmgrammar-hl
  void lpcWorks() {
    useShortNames();
    QVERIFY(QDir().mkpath(UserGrammars::dir()));
    QVERIFY(QFile::copy(mdvtest::fixture(QStringLiteral("lpc.tmLanguage.json")),
                        UserGrammars::dir() +
                            QStringLiteral("/lpc.tmLanguage.json")));
    UserGrammars::refresh();
    const QString code = QStringLiteral("private nosave mapping exits;\n"
                                        "// A comment\n"
                                        "int go(object who) {\n"
                                        "  write(\"hi %s\\n\" + 0x10);\n"
                                        "  return 1;\n"
                                        "}\n");
    const QString html = highlightCode(code, QStringLiteral("lpc"));
    QCOMPARE(visibleText(html), code);
    QCOMPARE(marked(html),
             QStringLiteral("{kw:private} {kw:nosave} {ty:mapping} exits;\n"
                            "{co:// A comment}\n"
                            "{ty:int} {fn:go}({ty:object} who) {\n"
                            "  {fn:write}({st:\"hi %s}{op:\\n}{st:\"} {op:+} "
                            "{nu:0x10});\n"
                            "  {kw:return} {nu:1};\n"
                            "}\n"));
  }
};

MDV_TEST_MAIN(TestHighlighter)
#include "tst_highlighter.moc"
