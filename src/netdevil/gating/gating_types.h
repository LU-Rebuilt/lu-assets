#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace lu::assets {

struct GatingError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// One way to gate content, e.g. HolidayEvent, and the values it can have, in order.
struct GatingGroup {
    std::string name;      // element name: MajorRelease, ReleaseVersion, HolidayEvent
    std::string id;        // "1", "2", "3"
    std::string tag_name;  // element name of the values: MajorReleaseTag, ReleaseVersionID, ...
    std::vector<std::string> values;  // the first one is "N/A"

    bool operator==(const GatingGroup&) const = default;
};

// Gating options (gating/GatingOptions.rgv).
struct GatingFile {
    std::vector<GatingGroup> groups;
    std::vector<std::string> unmodeled;  // anything the model does not hold; none in the shipped file
};

} // namespace lu::assets
