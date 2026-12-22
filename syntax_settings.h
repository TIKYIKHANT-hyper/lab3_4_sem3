#ifndef SYNTAX_SETTINGS_H
#define SYNTAX_SETTINGS_H

#include <QColor>
#include <QFile>
#include <QFont>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QTextCharFormat>
#include <QVector>
#include <QXmlStreamReader>
#include <memory>

struct HighlightRule {
    QRegularExpression pattern;
    QTextCharFormat format;
};

struct SyntaxDefinition {
    QString id;
    QString name;
    QStringList extensions;
    QVector<HighlightRule> rules;
};

//interface
class ISettingsLoader {
public:
    virtual ~ISettingsLoader() = default;
    virtual QVector<SyntaxDefinition> load(const QString& filePath) = 0;
};

//xml loader
class XmlSettingsLoader : public ISettingsLoader {
public:
    QVector<SyntaxDefinition> load(const QString& filePath) override {
        QVector<SyntaxDefinition> result;
        QFile file(filePath);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return result;
        }

        QXmlStreamReader xml(&file);
        SyntaxDefinition currentSyntax;
        HighlightRule currentRule;
        bool inSyntax = false;
        bool inRule = false;

        while (!xml.atEnd()) {
            xml.readNext();

            if (xml.isStartElement()) {
                const QString tag = xml.name().toString();
                const auto attrs = xml.attributes();

                if (tag == "syntax") {
                    currentSyntax = SyntaxDefinition{};
                    currentSyntax.id = attrs.value("id").toString();
                    currentSyntax.name = attrs.value("name").toString();
                    const QString extList = attrs.value("ext_list").toString();
                    for (const QString& ext : extList.split(',', Qt::SkipEmptyParts)) {
                        currentSyntax.extensions.append(ext.trimmed().toLower());
                    }
                    inSyntax = true;
                } else if (tag == "rule" && inSyntax) {
                    currentRule = HighlightRule{};
                    inRule = true;
                } else if (tag == "pattern" && inRule) {
                    currentRule.pattern = QRegularExpression(attrs.value("value").toString());
                } else if (tag == "format" && inRule) {
                    if (attrs.hasAttribute("foreground")) {
                        currentRule.format.setForeground(QColor(attrs.value("foreground").toString()));
                    }
                    if (attrs.hasAttribute("font_weight")) {
                        int w = attrs.value("font_weight").toInt();
                        if (w >= 75 && w < 100) {
                            currentRule.format.setFontWeight(QFont::Bold);
                        } else if (w >= 600) {
                            currentRule.format.setFontWeight(QFont::Bold);
                        } else {
                            currentRule.format.setFontWeight(QFont::Normal);
                        }
                    }
                }
            } else if (xml.isEndElement()) {
                const QString tag = xml.name().toString();
                if (tag == "rule" && inRule) {
                    if (currentRule.pattern.isValid()) {
                        currentSyntax.rules.append(currentRule);
                    }
                    inRule = false;
                } else if (tag == "syntax" && inSyntax) {
                    result.append(currentSyntax);
                    inSyntax = false;
                }
            }
        }
        return result;
    }
};

class SettingsManager {
public:
    explicit SettingsManager(std::unique_ptr<ISettingsLoader> strategy)
        : loader_(std::move(strategy)) {}

    void setStrategy(std::unique_ptr<ISettingsLoader> strategy) {
        loader_ = std::move(strategy);
    }

    bool loadFromFile(const QString& filePath) {
        if (!loader_) return false;
        syntaxes_ = loader_->load(filePath);
        return !syntaxes_.isEmpty();
    }

    const SyntaxDefinition* findByExtension(const QString& ext) const {
        const QString lowerExt = ext.toLower();
        for (const auto& syntax : syntaxes_) {
            if (syntax.extensions.contains(lowerExt)) {
                return &syntax;
            }
        }
        return nullptr;
    }

private:
    std::unique_ptr<ISettingsLoader> loader_;
    QVector<SyntaxDefinition> syntaxes_;
};

#endif
