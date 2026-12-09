// Syntax highlighting of code blocks (src/Highlighter.*).
//
// highlightCode() turns a snippet into HTML spans coloured from the active
// content theme. The contract that matters most: it only ever *decorates* —
// the text a reader sees (and copies) is exactly the text that went in.

#include <QRegularExpression>

#include "ContentTheme.h"
#include "Highlighter.h"
#include "TestSupport.h"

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
    QTest::newRow("unicode") << "python"
                             << QString::fromUtf8("s = \"héllo 🇨🇦 wörld\"");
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
    const QString html = highlightCode(
        QStringLiteral("class A {}; auto s = \"hi\"; // note"),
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
};

MDV_TEST_MAIN(TestHighlighter)
#include "tst_highlighter.moc"
