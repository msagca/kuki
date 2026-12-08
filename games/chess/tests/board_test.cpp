#include <board.hpp>
#include <gtest/gtest.h>
using namespace chess;
namespace {
/// @brief A square by its name as it is written, `e4`.
auto At(const char file, const int rank) -> int {
  return Board::SquareOf(file - 'a', rank - 1);
}
} // namespace
// A move typed as its destination alone, `e4`, is the one legal move there.
TEST(BoardOnly, DestinationReachedByOnePiece) {
  const Board board;
  const auto move = board.Only(-1, Board::FileOf(At('e', 4)), Board::RankOf(At('e', 4)));
  ASSERT_TRUE(move);
  EXPECT_EQ(move->from, At('e', 2));
  EXPECT_EQ(move->to, At('e', 4));
}
// f3 is the f-pawn's and the king's knight's, so naming it alone says nothing.
TEST(BoardOnly, DestinationReachedByTwoPiecesIsNone) {
  const Board board;
  EXPECT_FALSE(board.Only(-1, Board::FileOf(At('f', 3)), Board::RankOf(At('f', 3))));
}
TEST(BoardOnly, DestinationReachedByNoPieceIsNone) {
  const Board board;
  EXPECT_FALSE(board.Only(-1, Board::FileOf(At('e', 5)), Board::RankOf(At('e', 5))));
  // A square of the mover's own is not somewhere to move to.
  EXPECT_FALSE(board.Only(-1, Board::FileOf(At('e', 2)), Board::RankOf(At('e', 2))));
}
// The side to move is the one whose pieces are asked: after e4, e5 is Black's e-pawn's.
TEST(BoardOnly, AsksTheSideToMove) {
  Board board;
  board.Apply(*board.Legal(At('e', 2), At('e', 4)));
  const auto move = board.Only(-1, Board::FileOf(At('e', 5)), Board::RankOf(At('e', 5)));
  ASSERT_TRUE(move);
  EXPECT_EQ(move->from, At('e', 7));
}
// With the piece known, a rank alone is enough when one of its moves alone lands on it.
TEST(BoardOnly, RankOfAKnownPiece) {
  const Board board;
  const auto twoAhead = board.Only(At('e', 2), -1, Board::RankOf(At('e', 4)));
  ASSERT_TRUE(twoAhead);
  EXPECT_EQ(twoAhead->to, At('e', 4));
  const auto oneAhead = board.Only(At('e', 2), -1, Board::RankOf(At('e', 3)));
  ASSERT_TRUE(oneAhead);
  EXPECT_EQ(oneAhead->to, At('e', 3));
  // The queen's knight reaches the third rank twice, on a3 and c3, and the fourth not at all.
  EXPECT_FALSE(board.Only(At('b', 1), -1, Board::RankOf(At('a', 3))));
  EXPECT_FALSE(board.Only(At('b', 1), -1, Board::RankOf(At('a', 4))));
}
// Nothing known is every move, which is never one.
TEST(BoardOnly, NothingKnownIsNone) {
  const Board board;
  EXPECT_FALSE(board.Only(-1, -1, -1));
}
