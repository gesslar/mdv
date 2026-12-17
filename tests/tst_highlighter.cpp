// Syntax highlighting of code blocks (src/Highlighter.*).
//
// highlightCode() turns a snippet into HTML spans coloured from the active
// content theme. The contract that matters most: it only ever *decorates* —
// the text a reader sees (and copies) is exactly the text that went in.

#include <QElapsedTimer>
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
    // --- True-up after #202: the selector, the long way round -----------
    const QString line = QStringLiteral("// @param");
    const QString added = QStringLiteral("{co:// }{kw:@param}");
    const QString plain = QStringLiteral("{co:// @param}");
    // At the top of the grammar, where no rule is open, but not in comments:
    // the commonest selector there is.
    QTest::newRow("the top level, comments left out")
        << "source.host - comment" << "" << "@a // @b"
        << "{kw:@a} {co:// @b}";
    QTest::newRow("the top level inside a doc comment loses to its pattern")
        << "source.host" << "" << "/** @c */"
        << "{co:/** }{va:@c}{co: */}";
    // Nothing before the "-": everywhere but there, as in VS Code.
    QTest::newRow("only what is left out") << "- comment" << "" << "@a // @b"
                                           << "{kw:@a} {co:// @b}";
    QTest::newRow("only what is left out, no space")
        << "-comment" << "" << "@a // @b"
        << "{kw:@a} {co:// @b}";
    QTest::newRow("a bare - is no selector") << "-" << "" << line << plain;
    // A scope matches whole names between dots, never part of one.
    QTest::newRow("part of a name") << "comment.lin" << "" << line << plain;
    QTest::newRow("the whole scope")
        << "comment.line.host" << "" << line << added;
    QTest::newRow("longer than the scope")
        << "comment.line.host.x" << "" << line << plain;
    QTest::newRow("part of an outer name")
        << "source.hos comment" << "" << line << plain;
    // Spaces, tabs and empty parts don't matter.
    QTest::newRow("spaces all round")
        << "  L:  comment.block.documentation  " << "" << "/** @param */"
        << "{co:/** }{kw:@param}{co: */}";
    QTest::newRow("a tab between scopes")
        << "source.host\\tcomment.line" << "" << line << added;
    QTest::newRow("a comma at the end")
        << "comment.line," << "" << line << added;
    QTest::newRow("empty parts") << ", ,comment.line" << "" << line << added;
    // What is left out.
    QTest::newRow("- with no space after it")
        << "comment -comment.line" << "" << line << plain;
    QTest::newRow("two left out, the second matching")
        << "comment - string - comment.line" << "" << line << plain;
    QTest::newRow("two left out, neither matching")
        << "comment - string - comment.block" << "" << line << added;
    QTest::newRow("a path left out")
        << "comment - source.host comment.line" << "" << line << plain;
    QTest::newRow("a path left out, in the wrong order")
        << "comment - comment.line source.host" << "" << line << added;
    QTest::newRow("what one part leaves out is its own")
        << "comment - comment.line, comment.line.host" << "" << line << added;
    QTest::newRow("a part that is left out doesn't lend its L:")
        << "L:comment.block.documentation - comment.block, "
           "comment.block.documentation"
        << "" << "/** @param */"
        << "{co:/** }{va:@param}{co: */}";
    // Only L:, R: and B: are prefixes.
    QTest::newRow("a small l: is no prefix")
        << "l:comment.line" << "" << line << plain;
    QTest::newRow("B: is read, and is not first")
        << "B:comment.block.documentation" << "" << "/** @param */"
        << "{co:/** }{va:@param}{co: */}";
    QTest::newRow("| isn't read")
        << "comment.line | string" << "" << line << plain;
    // injectTo.
    QTest::newRow("injectTo names this one among others")
        << "comment.line" << "'injectTo':['source.other','source.host'],"
        << line << added;
    QTest::newRow("injectTo that is no list is as if absent")
        << "comment.line" << "'injectTo':'source.other'," << line << added;
    QTest::newRow("an empty injectTo adds to nothing")
        << "comment.line" << "'injectTo':[]," << line << plain;
    QTest::newRow("injectTo of things that aren't names")
        << "comment.line" << "'injectTo':[1,null]," << line << plain;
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

  // --- True-up after #202 ----------------------------------------------
  //
  // #202 was written without a machine to run on; these go through what its
  // own tests left out.

  // "L:" is ahead of everything, the end of the open rule included; without
  // it the end comes first, wherever the rule says its end goes.
  void anInjectionMarkedFirstBeatsTheOpenRulesEnd_data() {
    QTest::addColumn<QString>("selector");
    QTest::addColumn<QString>("rule");
    QTest::addColumn<QString>("expected");
    QTest::newRow("L:") << "L:string" << "" << "{st:<a}{kw:>}{st: b}";
    QTest::newRow("no prefix") << "string" << "" << "{st:<a>} b";
    QTest::newRow("no prefix, end applied last")
        << "string" << "'applyEndPatternLast':true," << "{st:<a>} b";
  }
  void anInjectionMarkedFirstBeatsTheOpenRulesEnd() {
    QFETCH(QString, selector);
    QFETCH(QString, rule);
    QFETCH(QString, expected);
    useShortNames();
    addGrammar(QStringLiteral("host.json"),
               QStringLiteral("'scopeName':'source.host','patterns':["
                              "{'begin':'<','end':'>',%1"
                              "'name':'string.quoted.host'}]")
                   .arg(rule));
    addGrammar(QStringLiteral("doc.json"),
               QStringLiteral("'scopeName':'doc.injection.host',"
                              "'injectionSelector':'%1',"
                              "'patterns':[{'match':'>','name':'keyword.tag'}]")
                   .arg(selector));
    QCOMPARE(hostLine(QStringLiteral("<a> b")), expected);
  }

  // Several files that add to one grammar are tried in the order of their
  // file names, capitals before small letters, on every system; the grammar's
  // own injections before any of them. "L:" still goes ahead of the rest.
  void severalInjectionsAreTriedInFileNameOrder_data() {
    QTest::addColumn<QStringList>("files");  // name, selector, scope: thrice
    QTest::addColumn<QString>("own");
    QTest::addColumn<QString>("expected");
    const QString kw = QStringLiteral("{co:// }{kw:@x}");
    const QString st = QStringLiteral("{co:// }{st:@x}");
    const QString ty = QStringLiteral("{co:// }{ty:@x}");
    using L = QStringList;
    QTest::newRow("a before b") << L{"a.json", "L:comment.line", "keyword.tag",
                                     "b.json", "L:comment.line", "string.tag"}
                                << "" << kw;
    QTest::newRow("the names the other way round")
        << L{"b.json", "L:comment.line", "keyword.tag",
             "a.json", "L:comment.line", "string.tag"}
        << "" << st;
    QTest::newRow("L: in the later file goes first")
        << L{"a.json", "comment.line",   "keyword.tag",
             "b.json", "L:comment.line", "string.tag"}
        << "" << st;
    QTest::newRow("capitals sort before small letters")
        << L{"abc.json", "L:comment.line", "keyword.tag",
             "Doc.json", "L:comment.line", "string.tag"}
        << "" << st;
    QTest::newRow("the grammar's own come before any file")
        << L{"a.json", "L:comment.line", "keyword.tag"}
        << ",'injections':{'L:comment.line':{'match':'@\\\\w+',"
           "'name':'entity.name.type.tag'}}"
        << ty;
  }
  void severalInjectionsAreTriedInFileNameOrder() {
    QFETCH(QStringList, files);
    QFETCH(QString, own);
    QFETCH(QString, expected);
    useShortNames();
    addGrammar(QStringLiteral("host.json"),
               QStringLiteral("'scopeName':'source.host','patterns':["
                              "{'begin':'//','end':'$',"
                              "'name':'comment.line.host'}]") +
                   own);
    for(qsizetype i = 0; i + 2 < files.size(); i += 3)
      addGrammar(
          files.at(i),
          QStringLiteral("'scopeName':'inj.%1','injectionSelector':"
                         "'%2','patterns':[{'match':'@\\\\w+',"
                         "'name':'%3'}]")
              .arg(QString::number(i), files.at(i + 1), files.at(i + 2)));
    QCOMPARE(hostLine(QStringLiteral("// @x")), expected);
  }

  // A grammar's own injections are tried in the alphabetical order of their
  // selectors, whichever is written first: JSON objects are read sorted. VS
  // Code goes by the order in the file; GRAMMARS.md says which mdv does.
  void aGrammarsOwnInjectionsAreTriedInSelectorOrder_data() {
    QTest::addColumn<QString>("injections");
    const QString line = QStringLiteral(
        "'L:comment.line':{'match':'TODO','name':'keyword.todo'}");
    const QString any =
        QStringLiteral("'L:comment':{'match':'TODO','name':'string.todo'}");
    QTest::newRow("as written") << any + u',' + line;
    QTest::newRow("the other way round") << line + u',' + any;
  }
  void aGrammarsOwnInjectionsAreTriedInSelectorOrder() {
    QFETCH(QString, injections);
    useShortNames();
    addGrammar(QStringLiteral("host.json"),
               QStringLiteral("'scopeName':'source.host','patterns':["
                              "{'begin':'//','end':'$',"
                              "'name':'comment.line.host'}],"
                              "'injections':{%1}")
                   .arg(injections));
    QCOMPARE(hostLine(QStringLiteral("// TODO")),
             QStringLiteral("{co:// }{st:TODO}"));
  }

  // One injection with no injectTo adds to every grammar it matches.
  void oneInjectionAddsToEveryGrammarItMatches() {
    useShortNames();
    for(const char *name : {"one", "two"})
      addGrammar(QLatin1String(name) + QStringLiteral(".json"),
                 QStringLiteral("'scopeName':'source.%1','patterns':["
                                "{'begin':'//','end':'$',"
                                "'name':'comment.line.x'}]")
                     .arg(QLatin1String(name)));
    addInjection(QStringLiteral("comment.line"));
    for(const char *name : {"one", "two"})
      QCOMPARE(
          marked(highlightCode(QStringLiteral("// @p"), QLatin1String(name))),
          QStringLiteral("{co:// }{kw:@p}"));
  }

  // Inside a capture's own patterns nothing is injected, whatever the
  // selector: there, only the capture is open, so a selector would be read
  // without the scopes around it.
  void nothingIsInjectedInsideACapture_data() {
    QTest::addColumn<QString>("selector");
    QTest::newRow("the capture's own scope") << "comment.line";
    QTest::newRow("a path down to it") << "source.host comment.line";
    QTest::newRow("leaving out what is around it")
        << "comment.line - source.host";
    QTest::newRow("marked first") << "L:comment.line";
  }
  void nothingIsInjectedInsideACapture() {
    QFETCH(QString, selector);
    useShortNames();
    addGrammar(
        QStringLiteral("host.json"),
        QStringLiteral("'scopeName':'source.host','patterns':[{'match':"
                       "'#(.*)$','captures':{'1':{'name':'comment.line.cap',"
                       "'patterns':[{'match':'zz','name':'string.z'}]}}}]"));
    addInjection(selector);
    QCOMPARE(hostLine(QStringLiteral("# @param zz")),
             QStringLiteral("#{co: @param }{st:zz}"));
  }

  // An injection that copied the grammar's scope name doesn't take its place:
  // where the grammar includes itself by name, it still gets itself.
  void anInjectionWithTheGrammarsScopeNameDoesNotReplaceIt() {
    useShortNames();
    addGrammar(QStringLiteral("host.json"),
               QStringLiteral("'scopeName':'source.host','patterns':["
                              "{'begin':'<','end':'>','name':'comment.x',"
                              "'patterns':[{'include':'source.host'}]},"
                              "{'match':'\\\\d+',"
                              "'name':'constant.numeric.host'}]"));
    addGrammar(QStringLiteral("doc.json"),
               QStringLiteral("'scopeName':'source.host',"
                              "'injectionSelector':'comment',"
                              "'patterns':[{'match':'@\\\\w+',"
                              "'name':'keyword.tag'}]"));
    QCOMPARE(hostLine(QStringLiteral("<1 @x> 2")),
             QStringLiteral("{co:<}{nu:1}{co: }{kw:@x}{co:>} {nu:2}"));
  }

  // A grammar that adds to others is no language by any of its names, and
  // takes none away from a grammar or a built-in language of the same name.
  void anInjectionTakesNoNameFromALanguage() {
    useShortNames();
    const QString python =
        highlightCode(QStringLiteral("import os"), QStringLiteral("python"));
    addHost();
    addGrammar(QStringLiteral("python.json"),
               QStringLiteral("'scopeName':'doc.a','name':'PlayDoc',"
                              "'aliases':['pd'],'fileTypes':['pdx'],"
                              "'injectionSelector':'comment.line',"
                              "'patterns':[{'match':'@\\\\w+',"
                              "'name':'keyword.tag'}]"));
    // Sorts before host.json, and has its base name.
    addGrammar(QStringLiteral("host.injection.json"),
               QStringLiteral("'scopeName':'doc.b',"
                              "'injectionSelector':'comment.block',"
                              "'patterns':[]"));
    for(const char *label : {"playdoc", "pd", "pdx"})
      QCOMPARE(
          marked(highlightCode(QStringLiteral("// @p"), QLatin1String(label))),
          QStringLiteral("// @p"));
    QCOMPARE(
        highlightCode(QStringLiteral("import os"), QStringLiteral("python")),
        python);
    QCOMPARE(hostLine(QStringLiteral("// @p")),
             QStringLiteral("{co:// }{kw:@p}"));
  }

  // In an injection, "#name" and $self are the injection's own, and $base is
  // the grammar it was added to.
  void anInjectionsIncludesAreItsOwnAndBaseIsTheGrammar() {
    useShortNames();
    addGrammar(QStringLiteral("host.json"),
               QStringLiteral("'scopeName':'source.host','patterns':["
                              "{'begin':'//','end':'$',"
                              "'name':'comment.line.host'},"
                              "{'match':'\\\\d+',"
                              "'name':'constant.numeric.host'}]"));
    addGrammar(QStringLiteral("doc.json"),
               QStringLiteral(
                   "'scopeName':'doc.inj',"
                   "'injectionSelector':'L:comment.line - meta.inner',"
                   "'patterns':[{'include':'#tag'},"
                   "{'begin':'<','end':'>','name':'meta.inner.base',"
                   "'patterns':[{'include':'$base'}]},"
                   "{'begin':'\\\\(','end':'\\\\)','name':'meta.inner.self',"
                   "'patterns':[{'include':'$self'}]}],"
                   "'repository':{'tag':{'match':'@\\\\w+',"
                   "'name':'keyword.tag'}}"));
    // The number is coloured through $base only, the tag in ( ) through $self
    // only: inside either, the selector leaves the injection out.
    QCOMPARE(hostLine(QStringLiteral("// @a <1 @b> (1 @c)")),
             QStringLiteral("{co:// }{kw:@a}{co: <}{nu:1}{co: @b> (1 }{kw:@c}"
                            "{co:)}"));
  }

  // An injected begin rule is offered again inside itself, since the selector
  // still matches there; leaving its own scope out stops that.
  void anInjectedRuleIsOfferedInsideItselfUnlessLeftOut_data() {
    QTest::addColumn<QString>("selector");
    QTest::addColumn<QString>("expected");
    QTest::newRow("offered again")
        << "L:comment.line" << "{co:// }{st:<a <b> c>}{co: d}";
    QTest::newRow("its own scope left out")
        << "L:comment.line - string" << "{co:// }{st:<a <b>}{co: c> d}";
  }
  void anInjectedRuleIsOfferedInsideItselfUnlessLeftOut() {
    QFETCH(QString, selector);
    QFETCH(QString, expected);
    useShortNames();
    addGrammar(QStringLiteral("host.json"),
               QStringLiteral("'scopeName':'source.host','patterns':["
                              "{'begin':'//','end':'$',"
                              "'name':'comment.line.host'}],"
                              "'injections':{'%1':{'begin':'<','end':'>',"
                              "'name':'string.x'}}")
                   .arg(selector));
    QCOMPARE(hostLine(QStringLiteral("// <a <b> c> d")), expected);
  }

  // The scopes a selector is matched against: a rule's contentName, each of
  // several names on one rule, and a begin/while rule on its later lines.
  void theScopesASelectorSeesAreAllTheOpenRules_data() {
    QTest::addColumn<QString>("rule");
    QTest::addColumn<QString>("selector");
    QTest::addColumn<QString>("code");
    QTest::addColumn<QString>("expected");
    QTest::newRow("contentName, inside only")
        << "{'begin':'<','end':'>','contentName':'meta.embedded.x'}"
        << "meta.embedded" << "@a <@b>"
        << "@a <{kw:@b}>";
    QTest::newRow("the second of two names")
        << "{'begin':'//','end':'$','name':'comment.line.host meta.doc'}"
        << "meta.doc" << "// @a"
        << "{co:// }{kw:@a}";
    QTest::newRow("a while rule, on every line it runs")
        << "{'begin':'^>','while':'^>','name':'comment.quoted.host'}"
        << "comment.quoted" << "> @a\n> @b\n@c"
        << "{co:> }{kw:@a}\n{co:> }{kw:@b}\n@c";
  }
  void theScopesASelectorSeesAreAllTheOpenRules() {
    QFETCH(QString, rule);
    QFETCH(QString, selector);
    QFETCH(QString, code);
    QFETCH(QString, expected);
    useShortNames();
    addGrammar(
        QStringLiteral("host.json"),
        QStringLiteral("'scopeName':'source.host','patterns':[%1]").arg(rule));
    addInjection(selector);
    QCOMPARE(hostLine(code), expected);
  }

  // What an injection includes from a grammar that isn't there is passed
  // over, and the rest of it still works. (The LPC doc grammar includes
  // Markdown's.)
  void anInjectionThatIncludesAMissingGrammarStillWorks() {
    useShortNames();
    addHost();
    addGrammar(QStringLiteral("doc.json"),
               QStringLiteral("'scopeName':'doc.injection.host',"
                              "'injectionSelector':'comment.line',"
                              "'patterns':[{'include':"
                              "'text.html.markdown#inline'},"
                              "{'include':'source.missing'},"
                              "{'include':'#missing'},"
                              "{'match':'@\\\\w+','name':'keyword.tag'}]"));
    QCOMPARE(hostLine(QStringLiteral("// @param")),
             QStringLiteral("{co:// }{kw:@param}"));
  }

  // The rules that match nothing, coming from an injection: at the top of
  // the grammar, where they are offered at every spot.
  void anInjectionCanNotHangTheApp_data() {
    QTest::addColumn<QString>("patterns");
    QTest::newRow("empty match") << "{'match':''}";
    QTest::newRow("empty begin and end") << "{'begin':'(?=a)','end':'(?=a)'}";
    QTest::newRow("begins the grammar inside itself")
        << "{'begin':'(?=a)','end':'z','patterns':[{'include':'$base'}]}";
    QTest::newRow("begins itself inside itself")
        << "{'begin':'(?=a)','end':'z','patterns':[{'include':'$self'}]}";
    QTest::newRow("a capture sent back to the grammar")
        << "{'match':'a+','captures':{'0':{'patterns':[{'include':'$base'}]}}}";
  }
  void anInjectionCanNotHangTheApp() {
    QFETCH(QString, patterns);
    addGrammar(
        QStringLiteral("toy.json"),
        QStringLiteral("'scopeName':'source.toy','patterns':["
                       "{'begin':'(?=a)','end':'z','name':'string.t'}]"));
    addGrammar(QStringLiteral("doc.json"),
               QStringLiteral("'scopeName':'doc.toy','injectionSelector':"
                              "'L:source.toy','patterns':[") +
                   patterns + QStringLiteral("]"));
    const QString code = QStringLiteral("aaa bbb\n").repeated(3000);
    QElapsedTimer timer;
    timer.start();
    QCOMPARE(visibleText(highlightCode(code, QStringLiteral("toy"))), code);
    // Seconds would be a hang to a reader; this takes a fraction of one.
    QVERIFY2(timer.elapsed() < 10000,
             qPrintable(QString::number(timer.elapsed())));
  }

  // injectTo goes by the grammar a code block is read with, not by one it
  // includes; a selector sees the scopes that are open, and an included
  // grammar's name is not one of them.
  void injectToGoesByTheGrammarTheBlockIsReadWith_data() {
    QTest::addColumn<QString>("selector");
    QTest::addColumn<QString>("extra");
    QTest::addColumn<QString>("expected");
    QTest::newRow("injectTo names the included grammar")
        << "comment.line" << "'injectTo':['source.host']," << "{co:// @p}";
    QTest::newRow("injectTo names the outer grammar")
        << "comment.line" << "'injectTo':['source.outer'],"
        << "{co:// }{kw:@p}";
    QTest::newRow("no injectTo") << "comment.line" << ""
                                 << "{co:// }{kw:@p}";
    QTest::newRow("a selector naming the included grammar")
        << "source.host comment.line" << "" << "{co:// @p}";
    QTest::newRow("a selector naming the outer grammar")
        << "source.outer comment.line" << "" << "{co:// }{kw:@p}";
  }
  void injectToGoesByTheGrammarTheBlockIsReadWith() {
    QFETCH(QString, selector);
    QFETCH(QString, extra);
    QFETCH(QString, expected);
    useShortNames();
    addHost();
    addGrammar(QStringLiteral("outer.json"),
               QStringLiteral("'scopeName':'source.outer','patterns':["
                              "{'include':'source.host'}]"));
    addInjection(selector, extra);
    QCOMPARE(
        marked(highlightCode(QStringLiteral("// @p"), QStringLiteral("outer"))),
        expected);
  }

  // The older XML form of a grammar that adds to others.
  void anInjectionInTheOlderXmlFormWorksToo() {
    useShortNames();
    addHost();
    mdvtest::writeFile(
        UserGrammars::dir(), QStringLiteral("doc.tmLanguage"),
        "<?xml version='1.0' encoding='UTF-8'?>\n"
        "<plist version='1.0'><dict><key>scopeName</key>"
        "<string>doc.injection.host</string>"
        "<key>injectionSelector</key><string>L:comment.line</string>"
        "<key>injectTo</key><array><string>source.host</string></array>"
        "<key>patterns</key><array><dict>"
        "<key>match</key><string>@\\w+</string><key>name</key>"
        "<string>keyword.tag</string></dict></array></dict></plist>");
    UserGrammars::refresh();
    QCOMPARE(hostLine(QStringLiteral("// @p")),
             QStringLiteral("{co:// }{kw:@p}"));
    QCOMPARE(marked(highlightCode(QStringLiteral("@p"), QStringLiteral("doc"))),
             QStringLiteral("@p"));
  }

  // A grammar file saved the way Windows editors save: a byte order mark and
  // CRLF line ends.
  void anInjectionSavedWithAByteOrderMarkAndCrlfWorks() {
    useShortNames();
    addHost();
    mdvtest::writeFile(
        UserGrammars::dir(), QStringLiteral("doc.json"),
        QByteArray("\xEF\xBB\xBF{\r\n  \"scopeName\": \"doc.injection.host\","
                   "\r\n  \"injectionSelector\": \"comment.line\",\r\n"
                   "  \"patterns\": [{\"match\": \"@\\\\w+\", "
                   "\"name\": \"keyword.tag\"}]\r\n}\r\n"));
    UserGrammars::refresh();
    QCOMPARE(hostLine(QStringLiteral("// @p")),
             QStringLiteral("{co:// }{kw:@p}"));
  }

  // Injections come and go with their files while mdv runs, and a file that
  // stops or starts being an injection changes what it is.
  void injectionsAreSeenTheNextTimeADocumentIsDrawn() {
    useShortNames();
    const QString host = QStringLiteral("```host\n// @p\n```\n");
    const QString doc = QStringLiteral("```doc\n@p\n```\n");
    const auto coloured = [](const QString &markdown) {
      return mdv::renderMarkdown(markdown).html.contains(
          QLatin1String("color:kw"));
    };
    addHost();
    QVERIFY(!coloured(host));  // and the host grammar is now built

    // Each version is a different length, so that the change is seen even
    // where a file's time is only kept to the second.
    const QByteArray rule =
        R"("patterns":[{"match":"@\\w+","name":"keyword.t"}])";
    const QString path = mdvtest::writeFile(
        UserGrammars::dir(), QStringLiteral("doc.json"),
        R"({"scopeName":"doc.x","injectionSelector":"comment.line",)" + rule +
            "}");
    QVERIFY(coloured(host));
    QVERIFY(!coloured(doc));

    // No longer an injection: a language of its own, called doc.
    mdvtest::writeFile(UserGrammars::dir(), QStringLiteral("doc.json"),
                       R"({"scopeName":"doc.x",)" + rule + "}");
    QVERIFY(!coloured(host));
    QVERIFY(coloured(doc));

    // An injection again, with another selector.
    mdvtest::writeFile(
        UserGrammars::dir(), QStringLiteral("doc.json"),
        R"({"scopeName":"doc.x","injectionSelector":"L:comment.line.host",)" +
            rule + "}");
    QVERIFY(coloured(host));
    QVERIFY(!coloured(doc));

    QVERIFY(QFile::remove(path));
    QVERIFY(!coloured(host));
  }

  // The doc comment grammar that goes with the LPC one, from the same place:
  // the pair #198 asked for. It has its own repository, includes the LPC
  // grammar and a Markdown one that isn't installed, and nests begin/while
  // rules. Without it a doc comment is one comment; with it, the code in an
  // @example and in a fenced block is LPC, and the comment still ends.
  void lpcDocCommentsWork() {
    useShortNames();
    QVERIFY(QDir().mkpath(UserGrammars::dir()));
    QVERIFY(QFile::copy(mdvtest::fixture(QStringLiteral("lpc.tmLanguage.json")),
                        UserGrammars::dir() +
                            QStringLiteral("/lpc.tmLanguage.json")));
    UserGrammars::refresh();
    const QString example = QStringLiteral("/**\n"
                                           " * Adds.\n"
                                           " * @example\n"
                                           " *  int x = 1;\n"
                                           " */\n"
                                           "int f() { return 1; }\n");
    const QString fenced = QStringLiteral("/**\n"
                                          " * ```lpc\n"
                                          " * return 0;\n"
                                          " * ```\n"
                                          " */\n"
                                          "int g;\n");
    const auto lines = [](const QString &code) {
      const QString html = highlightCode(code, QStringLiteral("lpc"));
      if(visibleText(html) != code) return QStringList{"(text changed)"};
      return marked(html).split(u'\n');
    };
    // Alone: the code in the comment isn't read as LPC.
    QCOMPARE(lines(example).value(3), QStringLiteral("{co: *  }int x = 1;"));
    QCOMPARE(lines(fenced).value(2), QStringLiteral("{co: * return 0;}"));

    QVERIFY(QFile::copy(
        mdvtest::fixture(QStringLiteral("lpcdoc.injection.tmLanguage.json")),
        UserGrammars::dir() +
            QStringLiteral("/lpcdoc.injection.tmLanguage.json")));
    UserGrammars::refresh();

    const QStringList withExample = lines(example);
    QCOMPARE(withExample.size(), 7);
    QCOMPARE(withExample.at(1), QStringLiteral("{co: * Adds.}"));
    QVERIFY2(withExample.at(3).contains(QLatin1String("{ty:int}")) &&
                 withExample.at(3).contains(QLatin1String("{nu:1}")),
             qPrintable(withExample.at(3)));
    QCOMPARE(withExample.at(4), QStringLiteral("{co: */}"));
    QCOMPARE(withExample.at(5),
             QStringLiteral("{ty:int} {fn:f}() { {kw:return} {nu:1}; }"));

    const QStringList withFence = lines(fenced);
    QCOMPARE(withFence.size(), 7);
    QVERIFY2(withFence.at(2).contains(QLatin1String("{kw:return}")) &&
                 withFence.at(2).contains(QLatin1String("{nu:0}")),
             qPrintable(withFence.at(2)));
    // The fence lines stay comment.
    QCOMPARE(withFence.at(1), QStringLiteral("{co: * ```lpc}"));
    QCOMPARE(withFence.at(3), QStringLiteral("{co: * ```}"));
    QCOMPARE(withFence.at(4), QStringLiteral("{co: */}"));
    QCOMPARE(withFence.at(5), QStringLiteral("{ty:int} g;"));

    // A fence inside @example is a fence, and the code in it LPC: not one
    // long string from the first backtick on.
    const QStringList fenceInExample =
        lines(QStringLiteral("/**\n"
                             " * Heals.\n"
                             " * @example\n"
                             " * ```lpc\n"
                             " * int x = query_hp();\n"
                             " * ```\n"
                             " */\n"
                             "int f() { return 1; }\n"));
    QCOMPARE(fenceInExample.size(), 9);
    QCOMPARE(fenceInExample.at(2), QStringLiteral("{co: * }{kw:@example}"));
    QCOMPARE(fenceInExample.at(3), QStringLiteral("{co: *} ```lpc"));
    QCOMPARE(fenceInExample.at(4),
             QStringLiteral("{co: *} {ty:int} x {op:=} {fn:query_hp}();"));
    QCOMPARE(fenceInExample.at(5), QStringLiteral("{co: *} ```"));
    QCOMPARE(fenceInExample.at(6), QStringLiteral("{co: */}"));
    QCOMPARE(fenceInExample.at(7),
             QStringLiteral("{ty:int} {fn:f}() { {kw:return} {nu:1}; }"));

    // It says what it is called and what it adds to.
    bool listed = false;
    for(const UserGrammars::File &file : UserGrammars::files()) {
      if(!file.injection) continue;
      listed = true;
      QCOMPARE(file.language, QStringLiteral("lpcdoc"));
      QCOMPARE(file.addsTo, QStringList({"source.lpc.lang-server"}));
      QVERIFY2(file.problem.isEmpty(), qPrintable(file.problem));
    }
    QVERIFY(listed);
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
