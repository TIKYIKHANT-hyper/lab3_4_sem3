#ifndef HIGHLIGHTER_H
#define HIGHLIGHTER_H

#include "syntax_settings.h"
#include <QSyntaxHighlighter>

class DynamicHighlighter : public QSyntaxHighlighter {
    Q_OBJECT

public:
    DynamicHighlighter(QTextDocument* parent, const QVector<HighlightRule>& rules)
        : QSyntaxHighlighter(parent), rules_(rules) {}

protected:
    void highlightBlock(const QString& text) override {
        for (const HighlightRule& rule : rules_) {
            QRegularExpressionMatchIterator it = rule.pattern.globalMatch(text);
            while (it.hasNext()) {
                QRegularExpressionMatch match = it.next();
                setFormat(match.capturedStart(), match.capturedLength(), rule.format);
            }
        }
    }

private:
    QVector<HighlightRule> rules_;
};

#endif // HIGHLIGHTER_H
