#pragma once

// Where a piece is cut (`UV.md` §2). The cut is the cheapest one that opens the piece to a disk: a
// tree of cheapest paths to the border and the dual tree of the longest loops leave the few edges
// that have to be cut (Erickson and Har-Peled 2004; Erickson and Whittlesey 2005). An edge is cheap
// in a groove and on the side nobody sees.

#include <optional>
#include <utility>
#include <vector>

#include "uv/piece.h"

namespace uzp::uv {

/// A border's radius (its length over 2 pi) against the radius of a disk of the piece's area: one
/// this wide stays open, as the socket of a limb.
inline constexpr double kOpenBorder = 0.22;
/// The same when the piece stretches too much with its smaller holes closed, as a foot with the
/// sockets of its claws.
inline constexpr double kOpenHole = 0.08;

/// How the seams of one piece are chosen. Edges are vertex pairs of the piece.
struct SeamRules {
    /// Per triangle, 0 (hidden) to 1 (in plain sight).
    std::vector<double> visible;
    std::vector<std::pair<std::int32_t, std::int32_t>> seams;      ///< edges that must be cut
    std::vector<std::pair<std::int32_t, std::int32_t>> not_seams;  ///< edges that must stay whole
    /// How many borders stay open, the longest first; the others are holes a cut need not reach.
    /// Unset: the longest, and each one at least `open_width` times as wide as the piece.
    std::optional<int> open_borders;
    double open_width = kOpenBorder;
};

/// A piece ready to be cut: its holes closed by fans of triangles, which come after its own, and
/// the graph of its edges.
class SeamGraph {
public:
    SeamGraph(const Piece& piece, SeamRules rules);

    /// The cut that opens the piece to a disk, by edge index of `topology()`.
    const std::vector<char>& base() const { return base_; }
    const Piece& closed() const { return closed_; }
    const Topology& topology() const { return topology_; }
    /// Triangles of the piece itself; the ones after them close holes.
    std::size_t real() const { return real_; }
    /// Whether an edge lies between two triangles of the piece itself.
    bool inside(std::size_t edge) const;
    double length(std::size_t edge) const { return length_[edge]; }

    /// `cut` and more cuts, each a cheapest path to a border or to a cut from one of the places
    /// that stretch most. `stretch` is per triangle of the piece; the places are apart from each
    /// other, the worst first, at most `most`.
    std::vector<std::vector<char>> ExtraCuts(const std::vector<char>& cut, const std::vector<double>& stretch,
                                             std::size_t most) const;

private:
    struct Link {
        std::int32_t to;
        std::int32_t edge;
    };
    struct Paths {
        std::vector<double> distance;
        std::vector<std::int32_t> previous;  // the edge towards the source, -1 at one
    };
    Paths Shortest(const std::vector<double>& weight, const std::vector<std::int32_t>& from,
                   double limit = -1.0) const;
    std::vector<std::int32_t> Rim(const std::vector<char>* cut) const;
    void Trace(const Paths& paths, std::int32_t vertex, std::vector<char>& cut) const;
    /// The edge between two points; throws `UvError` when there is none.
    std::size_t EdgeOf(std::int32_t a, std::int32_t b) const;
    /// Whether the piece's own triangles hang together across the edges `cut` leaves.
    bool Whole(const std::vector<char>& cut) const;
    void CloseHoles(const Piece& piece, const SeamRules& rules);
    void Weigh(const SeamRules& rules);
    void FindBase(const SeamRules& rules);

    Piece closed_;
    Topology topology_;
    std::size_t real_ = 0;
    std::vector<std::size_t> begin_;
    std::vector<Link> links_;
    std::vector<double> length_, cost_, extra_cost_;
    std::vector<char> base_;
};

}  // namespace uzp::uv
