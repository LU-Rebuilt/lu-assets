#pragma once

#include "lego/brick_assembly/brick_definition.h"
#include <functional>
#include <stop_token>

namespace lu::assets {

struct PlacedConnector {
    int part;
    BrickConnector site;
};

enum class ConnectionKind { None, Attachment, Contact };

// These are geometric matches at a fixed pose. They don't simulate insertion,
// collision, travel limits or gear motion.
ConnectionKind connection_kind(const BrickConnector& a, const BrickConnector& b);

struct BrickConnection {
    size_t first, second; // indices in BrickGraph::sites
    ConnectionKind kind;
};

struct BrickGraph {
    std::vector<int> parts; // includes isolated parts
    std::vector<PlacedConnector> sites;
    std::vector<BrickConnection> edges;
};

struct ConnectionLimits {
    size_t max_sites;
    size_t max_comparisons;
    std::stop_token cancel{};
};

// Resolve local connector sites once per distinct design. The result uses
// model coordinates and Part refIDs, independent of any saved rigid groups.
using ConnectorLookup = std::function<std::vector<BrickConnector>(int design)>;
BrickGraph brick_graph(const LxfmlFile& file, const ConnectorLookup& lookup, ConnectionLimits limits);

} // namespace lu::assets
