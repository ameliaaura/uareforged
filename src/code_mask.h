#ifndef UA_CODE_MASK_H
#define UA_CODE_MASK_H

#include <string>

// "Hide invite codes on screen": the co-op page draws invite codes, reply codes and network addresses as dots, so a
// stream or a screenshot does not give them away. Only what is drawn changes; the codes themselves (copy, join) stay
// as they are.
namespace CodeMask
{

// every symbol of a whole value (a code row, a typed field) as `dot`; dashes and spaces stay, so a masked code keeps
// its groups
std::string Dots(const std::string &value, const std::string &dot);

// a line of text with every invite or reply code (at least three groups of four symbols of the code alphabet, the
// first or the last of them maybe shorter: every length the game makes) and every IPv4 or IPv6 address (with a port, if any) in it as dots; the rest of the line as it was
std::string Line(const std::string &text, const std::string &dot);

}

#endif
