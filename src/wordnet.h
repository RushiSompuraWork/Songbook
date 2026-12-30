#pragma once

#include <QString>
#include <QVariantMap>

// Open English WordNet (CC BY 4.0), the offline dictionary, read from its
// plain files (WordNet's own format): index.<part> lists each word with
// where its senses start in data.<part>, and <part>.exc the irregular forms.
namespace WordNet {

bool installed(const QString &dir);
// {meanings: [{part, definitions: [{text, example}]}]} as the online
// dictionary's answers are kept; empty when it doesn't have the word.
QVariantMap lookUp(const QString &dir, const QString &word);

}    // namespace WordNet
