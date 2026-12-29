#ifndef CHORDKEYFILTER_H
#define CHORDKEYFILTER_H

#include <KeyEvent.h>
#include <Keybinds.h>
#include <algorithm>
#include <unordered_set>
#include <vector>

// Keeps the key of an editor command out of the input the running game gets, until the key goes up. Only chords
// with Ctrl, Alt or Super are commands here: a bare or Shift chord ("1", "T") is a key a game needs to be tested
// with. The modifiers are down before the chord is known, so they still reach the game.
class ChordKeyFilter {
public:
  // A chord the editor just acted on.
  void claim(const KeyChord& chord)
  {
    // GLFW's Ctrl, Alt and Super bits (see KeyChord).
    constexpr int commandModifiers = 0x2 | 0x4 | 0x8;
    if ((chord.mods & commandModifiers) != 0)
    {
      m_claimed.insert(chord.key);
    }
  }

  // Call on every capture with the unfiltered held keys, so a released key is forgotten.
  void filter(std::vector<int>& keys, std::vector<KeyEvent>& keyEvents)
  {
    std::erase_if(keyEvents, [this](const KeyEvent& event) { return m_claimed.contains(event.key); });
    std::erase_if(m_claimed, [&keys](const int key) { return std::ranges::find(keys, key) == keys.end(); });
    std::erase_if(keys, [this](const int key) { return m_claimed.contains(key); });
  }

private:
  std::unordered_set<int> m_claimed;
};

#endif  // CHORDKEYFILTER_H
