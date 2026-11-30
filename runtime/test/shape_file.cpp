// Validate indexed key records against the supplied submesh vertex count.
#include "../src/shape_file.h"
#include <cassert>

int main() {
    const std::string header = "\"patch\" indexed\n";
    for (const auto invalid : {"0 1 2 3\n0 4 5 6\nend\n", "4376 1 2 3\nend\n",
             "-1 1 2 3\nend\n", "-18446744073709551615 1 2 3\nend\n", "1.5 2 3\nend\n",
             "0 1 nan 3\nend\n", "0 1 inf 3\nend\n", "0 2.3.4 5\nend\n",
             "0 1 2 3 extra\nend\n", "end\n", "0 1 2 3\n"}) {
        std::istringstream bad(header + invalid);
        assert(!mhwi::read_shape_record(bad, 4376));
    }
    std::istringstream valid(header + "4375 1 2 3\nend\n");
    const auto shape = mhwi::read_shape_record(valid, 4376);
    assert(shape && shape->name == "patch" && shape->by_vertex.size() == 4376);
    assert((shape->offset_at(4375) == std::array<float, 3>{1, 2, 3}));
    assert((shape->offset_at(0) == std::array<float, 3>{}));
}
