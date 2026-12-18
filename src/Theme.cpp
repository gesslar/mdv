#include "Theme.h"

namespace mdv {

// --- Palette -----------------------------------------------------------

QColor Theme::commentGray() { return {0x636363U}; }
QColor Theme::tagGray() { return {0x808080U}; }
QColor Theme::neutralGray() { return {0xadadadU}; }
QColor Theme::labelGray() { return {0xc8c8c8U}; }

QColor Theme::headerBlue() { return {0x4a6fbfU}; }
QColor Theme::listBlue() { return {0x6080b5U}; }
QColor Theme::keywordBlue() { return {0x739abdU}; }
QColor Theme::constantBlue() { return {0x509fbeU}; }
QColor Theme::variableBlue() { return {0x6ca1bcU}; }

QColor Theme::typeTeal() { return {0x59ab99U}; }
QColor Theme::numberGreen() { return {0x8aa168U}; }
QColor Theme::functionOlive() { return {0xa7a776U}; }

QColor Theme::selectorTan() { return {0xcfbd98U}; }
QColor Theme::stringPeach() { return {0xbe917fU}; }
QColor Theme::regexRust() { return {0xa16362U}; }
QColor Theme::controlPink() { return {0xb890b4U}; }
QColor Theme::regexpViolet() { return {0x646695U}; }

QColor Theme::invalidRed() { return {0xf44747U}; }

// --- Editor surface (theme.colors) -------------------------------------

QColor Theme::editorBackground() { return {0x0f0f0fU}; }
QColor Theme::editorForeground() { return {0xbebebeU}; }

// VS Code uses #RRGGBBAA. QColor::fromString understands this in Qt 6.
QColor Theme::editorSelection() { return QColor::fromRgba(0x90bde540U); }
QColor Theme::editorLineHighlight() { return QColor::fromRgba(0x181818bfU); }
QColor Theme::editorLineNumber() { return QColor::fromRgba(0x6691b980U); }
QColor Theme::editorLineNumberActive() { return QColor::fromRgba(0x6691b9e6U); }

// --- Token → QTextCharFormat -------------------------------------------

QTextCharFormat Theme::formatFor(Token t) {
  QTextCharFormat f;

  switch(t) {
  case Text:
    f.setForeground(editorForeground());
    break;

  case Comment:
    f.setForeground(commentGray());
    break;
  case Keyword:
    f.setForeground(keywordBlue());
    break;
  case ControlFlow:
    f.setForeground(controlPink());
    break;
  case Operator:
    f.setForeground(neutralGray());
    break;
  case Number:
    f.setForeground(numberGreen());
    break;
  case String:
    f.setForeground(stringPeach());
    break;
  case StringEscape:
    f.setForeground(selectorTan());
    break;
  case Character:
    f.setForeground(keywordBlue());
    break;
  case Regex:
    f.setForeground(regexRust());
    break;
  case Constant:
    f.setForeground(constantBlue());
    break;
  case Variable:
    f.setForeground(variableBlue());
    break;
  case Function:
    f.setForeground(functionOlive());
    break;
  case Type:
  case Class:
    f.setForeground(typeTeal());
    break;
  case Attribute:
    f.setForeground(variableBlue());
    break;
  case Tag:
  case Preprocessor:
    f.setForeground(keywordBlue());
    break;
  case Label:
    f.setForeground(labelGray());
    break;
  case Invalid:
    f.setForeground(invalidRed());
    f.setFontUnderline(true);
    f.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    break;

  case MarkupHeading:
  case MarkupBold:
    f.setForeground(keywordBlue());
    f.setFontWeight(QFont::Bold);
    break;
  case MarkupItalic:
    f.setForeground(controlPink());
    f.setFontItalic(true);
    break;
  case MarkupCode:
    f.setForeground(stringPeach());
    break;
  case MarkupQuote:
    f.setForeground(commentGray());
    break;
  case MarkupList:
    f.setForeground(listBlue());
    break;
  case MarkupInserted:
    f.setForeground(numberGreen());
    break;
  case MarkupDeleted:
    f.setForeground(stringPeach());
    break;
  case MarkupChanged:
    f.setForeground(keywordBlue());
    break;
  }

  return f;
}

}  // namespace mdv
