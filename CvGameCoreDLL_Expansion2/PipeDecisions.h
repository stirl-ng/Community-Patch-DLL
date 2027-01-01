#pragma once

// Decisions that hold up the end of a turn and that a person makes in a popup:
// a free great person, an ideology, votes in the World Congress, and so on.
// See "Decisions" in docs/protocol-v2.md in llm-civ.

#include <string>
#include <utility>
#include <vector>

namespace PipeDecisions
{
	// A JSON array with each open decision of the player and its options
	std::string ListJson(PlayerTypes ePlayer);

	// Take one option that ListJson offers. Returns an empty string, or the reason for a refusal.
	std::string Choose(PlayerTypes ePlayer, const std::string& kind, const std::string& option, int iVotes);

	// For found_religion and enhance_religion, which take one option from each group ("founder belief", 12).
	// Returns an empty string if the decision is open and every pick is on its list, or the reason for a refusal.
	std::string CheckPicks(PlayerTypes ePlayer, const std::string& kind, const std::vector<std::pair<std::string, int> >& picks);

	// The city where the Great Prophet founded the religion that waits for its beliefs, or NULL
	CvCity* FoundingCity(PlayerTypes ePlayer);
}
