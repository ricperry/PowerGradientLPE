// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <string>

class SPDocument;
class SPShape;

namespace Inkscape {
namespace Extension { class Output; }
namespace XML { struct Document; class Node; }

namespace PowerGradientExport {

// Used exclusively by the Export dialog, after page/selection filtering.
enum class Format { Other, Plain, Mesh, Bitmap, Page, Unsupported };
bool needed(SPDocument *document);
Format format(Extension::Output const *extension, SPDocument *document);
bool isSource(SPDocument const *document, std::string const &filename);
std::string save(SPDocument &copy, Extension::Output &extension, Format format,
                 std::string const &filename);

bool writeCompact(XML::Document *xml, char const *base, std::string const &filename);

} // namespace PowerGradientExport
namespace LivePathEffect {
bool renderPowerGradient(XML::Node *group, SPShape *path, std::string const &prefix, bool mesh);
}
} // namespace Inkscape
