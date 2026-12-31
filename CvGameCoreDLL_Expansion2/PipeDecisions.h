#pragma once

// Decisions that hold up the end of a turn and that a person makes in a popup:
// a free great person, an ideology, votes in the World Congress, and so on.
// See "Decisions" in docs/protocol-v2.md in llm-civ.

#include <string>

namespace PipeDecisions
{
	// A JSON array with each open decision of the player and its options
	std::string ListJson(PlayerTypes ePlayer);

	// Take one option that ListJson offers. Returns an empty string, or the reason for a refusal.
	std::string Choose(PlayerTypes ePlayer, const std::string& kind, const std::string& option, int iVotes);
}
