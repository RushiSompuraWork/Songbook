#pragma once

#include <QVariantList>

// The user guide the app shows: docs/guide.md and the add-ons' own files,
// built in. One topic for each heading, as {name, addon, text, blocks}; a
// block is {t: words} or one row of a table, {k: the key, a: what it does}.
namespace guide {
QVariantList topics();
}
