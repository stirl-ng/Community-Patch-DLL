#pragma once

// Talks with AI leaders in a game without a person, where nobody can click on the leader screen.
// What a leader says goes to the pipe. A question or an offer stays open until the end of the turn
// after the one it was made in. An answer has the effect of the button a person would click.
// See "AI leaders" in docs/protocol-v2.md in llm-civ.

#include <string>

class CvDeal;

namespace PipeDiplomacy
{
	// A leader speaks to the active player. If the leader screen would show buttons, the message carries them as answers.
	void Say(PlayerTypes eLeader, DiploUIStateTypes eState, const char* szMessage, LeaderheadAnimationTypes eAnimation, int iData);

	// A leader puts a deal to the active player
	void Offer(PlayerTypes eLeader, const CvDeal& deal, DiploUIStateTypes eState, const char* szMessage, LeaderheadAnimationTypes eAnimation);
	CvDeal* GetOffer(PlayerTypes eLeader, DiploUIStateTypes& eState); // NULL if there is none
	void RemoveOffer(PlayerTypes eLeader);
	// What the Refuse button does, and closing the screen: a demand or a request counts as refused
	void RefuseOffer(PlayerTypes eLeader, DiploUIStateTypes eState);

	// Ends the questions and offers that got no answer, and tells the player. For the start of the active player's turn.
	void Expire();

	// Commands. They return the fields of the reply, each with a comma in front.
	std::string Answer(int iQuestion, int iAnswer);
	std::string Talk(PlayerTypes eLeader, const std::string& topic, PlayerTypes eAbout);

	// For dlltest: makes a leader say something now that they would say only in a rare situation.
	// Refused unless the game was started with CIV_LLM_TEST set.
	std::string TestStatement(PlayerTypes eLeader, int iStatement, PlayerTypes eAbout);

	// What the player can bring up with a leader now, as fields with a comma in front
	std::string Topics(PlayerTypes eLeader);
}
