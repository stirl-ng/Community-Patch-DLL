// PipeDiplomacy.cpp - what AI leaders say and ask, the answers, and what the player can say to them

#include "CvGameCoreDLLPCH.h"
#include "PipeDiplomacy.h"
#include "PipeViews.h"
#include "GameStatePipe.h"
#include "CvDealAI.h"
#include "CvDealClasses.h"
#include "CvDiplomacyAI.h"
#include "CvEspionageClasses.h"
#include "CvGame.h"
#include "CvGameCoreUtils.h"
#include "CvInfos.h"
#include "CvMinorCivAI.h"
#include "CvPlayerAI.h"
#include "CvReligionClasses.h"
#include "CvTeam.h"
#include "CvTypes.h"

#include <list>
#include <map>
#include <sstream>
#include <vector>

// must be included after all other headers
#include "LintFree.h"

namespace
{
	struct OpenOffer
	{
		CvDeal deal;
		DiploUIStateTypes eState;
		int iTurn;
	};

	struct Question
	{
		int iID;
		PlayerTypes eLeader;
		DiploUIStateTypes eState;
		int iData; // the third player, for the states that have one
		int iTurn;
		bool bAtWar;
	};

	// A button of the leader screen
	struct AnswerOption
	{
		int iAnswer;
		FromUIDiploEventTypes eEvent; // NO_FROM_UI_DIPLO_EVENT: the button only closes the screen
		int iArg2;
		std::string text;
		std::string note;
	};

	std::map<PlayerTypes, OpenOffer> s_offers;
	std::list<Question> s_questions;
	int s_iLastQuestion = 0;

	PlayerTypes Me()
	{
		return GC.getGame().getActivePlayer();
	}

	CvDiplomacyAI* Mind(PlayerTypes ePlayer)
	{
		return GET_PLAYER(ePlayer).GetDiplomacyAI();
	}

	bool AtWar(PlayerTypes ePlayer)
	{
		return GET_TEAM(GC.getGame().getActiveTeam()).isAtWar(GET_PLAYER(ePlayer).getTeam());
	}

	bool IsMajor(int iPlayer)
	{
		return iPlayer >= 0 && iPlayer < MAX_MAJOR_CIVS;
	}

	std::string Quote(const std::string& text)
	{
		return "\"" + PipeJson::Escape(text) + "\"";
	}

	std::string Refused(const char* szCode, const std::string& message)
	{
		return std::string(",\"success\":false,\"error\":{\"code\":\"") + szCode + "\",\"message\":" + Quote(message) + "}";
	}

	void Push(const std::string& json)
	{
		GC.getGame().GetGameStatePipe().SendMessage(json);
	}

	// A lower turn means that another save was loaded
	bool IsOpen(int iTurn)
	{
		const int iAge = GC.getGame().getGameTurn() - iTurn;
		return iAge >= 0 && iAge <= 1;
	}

	// --- What a leader says ------------------------------------------------------

	// What a deal item is, in words. Empty for the rare kinds that the numbers have to describe.
	std::string DealItemText(const CvTradedItem& item)
	{
		std::ostringstream os;
		switch (item.m_eItemType)
		{
		case TRADE_ITEM_GOLD:
			os << item.m_iData1 << " gold";
			break;
		case TRADE_ITEM_GOLD_PER_TURN:
			os << item.m_iData1 << " gold per turn for " << item.m_iDuration << " turns";
			break;
		case TRADE_ITEM_MAPS:
			os << "world map";
			break;
		case TRADE_ITEM_RESOURCES:
		{
			CvResourceInfo* pInfo = GC.getResourceInfo((ResourceTypes)item.m_iData1);
			os << item.m_iData2 << " " << (pInfo ? pInfo->GetDescription() : "resource") << " for " << item.m_iDuration << " turns";
			break;
		}
		case TRADE_ITEM_CITIES:
		{
			CvPlot* pPlot = GC.getMap().plot(item.m_iData1, item.m_iData2);
			CvCity* pCity = pPlot ? pPlot->getPlotCity() : NULL;
			os << "the city " << (pCity ? pCity->getName().c_str() : "");
			break;
		}
		case TRADE_ITEM_OPEN_BORDERS:
			os << "open borders for " << item.m_iDuration << " turns";
			break;
		case TRADE_ITEM_DEFENSIVE_PACT:
			os << "defensive pact for " << item.m_iDuration << " turns";
			break;
		case TRADE_ITEM_RESEARCH_AGREEMENT:
			os << "research agreement for " << item.m_iDuration << " turns";
			break;
		case TRADE_ITEM_PEACE_TREATY:
			os << "peace treaty for " << item.m_iDuration << " turns";
			break;
		case TRADE_ITEM_THIRD_PARTY_PEACE:
			os << "peace with " << PipeViews::PlayerName(GET_TEAM((TeamTypes)item.m_iData1).getLeaderID());
			break;
		case TRADE_ITEM_ALLOW_EMBASSY:
			os << "embassy";
			break;
		case TRADE_ITEM_DECLARATION_OF_FRIENDSHIP:
			os << "declaration of friendship";
			break;
		case TRADE_ITEM_TECHS:
		{
			CvTechEntry* pInfo = GC.getTechInfo((TechTypes)item.m_iData1);
			os << "technology " << (pInfo ? pInfo->GetDescription() : "");
			break;
		}
		default:
			break;
		}
		return os.str();
	}

	std::string DealJson(const CvDeal& deal)
	{
		std::ostringstream os;
		os << "{\"from_player\":" << static_cast<int>(deal.m_eFromPlayer);
		os << ",\"to_player\":" << static_cast<int>(deal.m_eToPlayer);
		os << ",\"duration\":" << deal.m_iDuration;
		os << ",\"items\":[";
		for (size_t i = 0; i < deal.m_TradedItems.size(); i++)
		{
			const CvTradedItem& item = deal.m_TradedItems[i];
			const std::string text = DealItemText(item);
			os << (i > 0 ? ",{" : "{");
			os << "\"item_type\":" << static_cast<int>(item.m_eItemType);
			if (!text.empty())
				os << ",\"text\":" << Quote(text);
			os << ",\"from_player\":" << static_cast<int>(item.m_eFromPlayer);
			os << ",\"duration\":" << item.m_iDuration;
			os << ",\"final_turn\":" << item.m_iFinalTurn;
			os << ",\"data1\":" << item.m_iData1;
			os << ",\"data2\":" << item.m_iData2;
			os << ",\"data3\":" << item.m_iData3;
			os << ",\"flag1\":" << (item.m_bFlag1 ? "true" : "false");
			os << "}";
		}
		os << "]}";
		return os.str();
	}

	// The message up to its last field, without the closing brace
	std::string MessageStart(const char* szType, PlayerTypes eLeader, DiploUIStateTypes eState)
	{
		std::ostringstream os;
		os << "{\"type\":\"" << szType << "\"";
		os << ",\"game_id\":" << CvPreGame::mapRandomSeed();
		os << ",\"player\":" << static_cast<int>(eLeader);
		os << ",\"player_name\":" << Quote(PipeViews::PlayerName(eLeader));
		os << ",\"diplo_ui_state\":" << static_cast<int>(eState);
		os << ",\"turn\":" << GC.getGame().getGameTurn();
		return os.str();
	}

	std::string SpokenStart(PlayerTypes eLeader, DiploUIStateTypes eState, const char* szMessage, LeaderheadAnimationTypes eAnimation)
	{
		std::ostringstream os;
		os << MessageStart("diplomatic_message", eLeader, eState);
		os << ",\"animation\":" << static_cast<int>(eAnimation);
		if (szMessage && szMessage[0] != '\0')
			os << ",\"message\":" << Quote(szMessage);
		return os.str();
	}

	// --- Questions ---------------------------------------------------------------

	// A text of the game database. Empty if it has none.
	std::string GameText(Localization::String text)
	{
		const char* szText = text.toUTF8();
		return (szText && strncmp(szText, "TXT_KEY_", 8) != 0) ? szText : "";
	}

	std::string GameText(const char* szKey)
	{
		return GameText(Localization::Lookup(szKey));
	}

	void Add(std::vector<AnswerOption>& options, FromUIDiploEventTypes eEvent, int iArg2, const char* szTextKey, const std::string& note = "")
	{
		AnswerOption option;
		option.iAnswer = static_cast<int>(options.size()) + 1; // the button number, which the events take as their first argument
		option.eEvent = eEvent;
		option.iArg2 = iArg2;
		option.text = GameText(szTextKey);
		if (option.text.empty())
			option.text = szTextKey;
		option.note = note;
		options.push_back(option);
	}

	std::string PromiseNote(int iTurns)
	{
		Localization::String text = Localization::Lookup("TXT_KEY_DIPLO_DURATION_PROMISE");
		text << iTurns * GC.getGame().getGameSpeedInfo().getOpinionDurationPercent() / 100;
		return GameText(text);
	}

	// The buttons that DiscussionDialog.lua shows for a state, in its order. Empty for a statement.
	std::vector<AnswerOption> Answers(PlayerTypes eLeader, DiploUIStateTypes eState, int iData)
	{
		std::vector<AnswerOption> options;
		const char* szLeaderCiv = GET_PLAYER(eLeader).getCivilizationShortDescriptionKey();
		const bool bThird = iData >= 0 && iData < MAX_CIV_PLAYERS;

		switch (eState)
		{
		case DIPLO_UI_STATE_BLANK_DISCUSSION_MEAN_HUMAN:
			Add(options, NO_FROM_UI_DIPLO_EVENT, 0, "TXT_KEY_DIPLO_DISCUSS_MESSAGE_SORRY");
			Add(options, FROM_UI_DIPLO_EVENT_MEAN_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_MESSAGE_DEAL", GameText("TXT_KEY_DIPLO_DISCUSS_MESSAGE_YOULL_PAY_TT"));
			break;
		case DIPLO_UI_STATE_BLANK_DISCUSSION_MEAN_AI:
		case DIPLO_UI_STATE_AI_DECLARED_WAR:
			Add(options, NO_FROM_UI_DIPLO_EVENT, 0, "TXT_KEY_DIPLO_DISCUSS_MESSAGE_OKAY");
			Add(options, FROM_UI_DIPLO_EVENT_MEAN_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_MESSAGE_YOULL_PAY",
				eState == DIPLO_UI_STATE_AI_DECLARED_WAR ? "" : GameText("TXT_KEY_DIPLO_DISCUSS_MESSAGE_YOULL_PAY_TT"));
			break;
		case DIPLO_UI_STATE_DISCUSS_AGGRESSIVE_MILITARY_WARNING:
		{
			Localization::String text = Localization::Lookup("TXT_KEY_DIPLO_DURATION_MILITARY_PROMISE");
			text << GD_INT_GET(MOVE_TROOPS_MEMORY_TURN_EXPIRATION);
			Add(options, FROM_UI_DIPLO_EVENT_AGGRESSIVE_MILITARY_WARNING_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_WE_MEAN_NO_HARM", GameText(text));
			Add(options, FROM_UI_DIPLO_EVENT_AGGRESSIVE_MILITARY_WARNING_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_TIME_TO_DIE", "You declare war on them at once.");
			break;
		}
		case DIPLO_UI_STATE_DISCUSS_I_ATTACKED_YOUR_MINOR_CIV:
		case DIPLO_UI_STATE_DISCUSS_I_BULLIED_YOUR_MINOR_CIV:
			if (bThird)
			{
				const FromUIDiploEventTypes eEvent = eState == DIPLO_UI_STATE_DISCUSS_I_ATTACKED_YOUR_MINOR_CIV ?
					FROM_UI_DIPLO_EVENT_I_ATTACKED_YOUR_MINOR_CIV_RESPONSE : FROM_UI_DIPLO_EVENT_I_BULLIED_YOUR_MINOR_CIV_RESPONSE;
				const char* szMinor = GET_PLAYER((PlayerTypes)iData).getCivilizationShortDescriptionKey();
				Localization::String forgive = Localization::Lookup("TXT_KEY_DIPLO_DISCUSS_PROTECTED_MINOR_FORGIVE_TT");
				forgive << szLeaderCiv << szMinor << GD_INT_GET(MINOR_FRIENDSHIP_DROP_DISHONOR_PLEDGE_TO_PROTECT) / -100;
				Localization::String dispute = Localization::Lookup("TXT_KEY_DIPLO_DISCUSS_PROTECTED_MINOR_DISPUTE_TT");
				dispute << szLeaderCiv << szMinor;
				Add(options, eEvent, iData, "TXT_KEY_DIPLO_DISCUSS_NO_DIVIDE", GameText(forgive));
				Add(options, eEvent, iData, "TXT_KEY_DIPLO_DISCUSS_YOU_WILL_PAY", GameText(dispute));
			}
			break;
		case DIPLO_UI_STATE_DISCUSS_YOU_ATTACKED_MINOR_CIV:
			Add(options, FROM_UI_DIPLO_EVENT_ATTACKED_MINOR_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_NOT_YOUR_BUSINESS");
			Add(options, FROM_UI_DIPLO_EVENT_ATTACKED_MINOR_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_WILL_WITHDRAW", GameText("TXT_KEY_DIPLO_DURATION_ATTACK_MINOR_PROMISE"));
			break;
		case DIPLO_UI_STATE_DISCUSS_YOU_BULLIED_MINOR_CIV:
			Add(options, FROM_UI_DIPLO_EVENT_BULLIED_MINOR_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_NOT_YOUR_BUSINESS");
			Add(options, FROM_UI_DIPLO_EVENT_BULLIED_MINOR_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_SORRY_FOR_BULLYING");
			break;
		case DIPLO_UI_STATE_DISCUSS_YOU_EXPANSION_WARNING:
			Add(options, FROM_UI_DIPLO_EVENT_EXPANSION_WARNING_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_SETTLE_WHAT_WE_PLEASE");
			Add(options, FROM_UI_DIPLO_EVENT_EXPANSION_WARNING_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_SORRY_FOR_SETTLING", PromiseNote(GD_INT_GET(EXPANSION_PROMISE_TURNS_EFFECTIVE)));
			break;
		case DIPLO_UI_STATE_DISCUSS_YOU_PLOT_BUYING_WARNING:
			Add(options, FROM_UI_DIPLO_EVENT_PLOT_BUYING_WARNING_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_NOT_YOUR_BUSINESS");
			Add(options, FROM_UI_DIPLO_EVENT_PLOT_BUYING_WARNING_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_SORRY_FOR_CLAIMING", PromiseNote(GD_INT_GET(BORDER_PROMISE_TURNS_EFFECTIVE)));
			break;
		case DIPLO_UI_STATE_DISCUSS_WORK_WITH_US:
			Add(options, FROM_UI_DIPLO_EVENT_WORK_WITH_US_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_YES_WORK_TOGETHER", "This is a declaration of friendship, which every leader sees.");
			Add(options, FROM_UI_DIPLO_EVENT_WORK_WITH_US_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_NO_GO_IT_ALONE");
			break;
		case DIPLO_UI_STATE_DISCUSS_COOP_WAR:
			if (bThird)
			{
				const std::string target = PipeViews::PlayerName((PlayerTypes)iData);
				Localization::String warn = Localization::Lookup("TXT_KEY_DIPLO_DISCUSS_HOW_DARE_YOU_TT");
				warn << szLeaderCiv << GET_PLAYER((PlayerTypes)iData).getCivilizationShortDescriptionKey();
				Add(options, FROM_UI_DIPLO_EVENT_COOP_WAR_RESPONSE, iData, "TXT_KEY_DIPLO_DISCUSS_SORRY_NO_INTEREST");
				Add(options, FROM_UI_DIPLO_EVENT_COOP_WAR_RESPONSE, iData, "TXT_KEY_DIPLO_DISCUSS_HOW_DARE_YOU", GameText(warn));
				Add(options, FROM_UI_DIPLO_EVENT_COOP_WAR_RESPONSE, iData, "TXT_KEY_DIPLO_DISCUSS_COOP_WAR_SOON", "You promise to join the war against " + target + " later.");
				Add(options, FROM_UI_DIPLO_EVENT_COOP_WAR_RESPONSE, iData, "TXT_KEY_DIPLO_DISCUSS_COOP_WAR_YES", "You both declare war on " + target + " at once.");
			}
			break;
		case DIPLO_UI_STATE_DISCUSS_AI_REQUEST_DENOUNCE:
			if (bThird)
			{
				Add(options, FROM_UI_DIPLO_EVENT_AI_REQUEST_DENOUNCE_RESPONSE, iData, "TXT_KEY_DIPLO_DISCUSS_DO_WHAT_WE_CAN", "You denounce " + PipeViews::PlayerName((PlayerTypes)iData) + " at once.");
				Add(options, FROM_UI_DIPLO_EVENT_AI_REQUEST_DENOUNCE_RESPONSE, iData, "TXT_KEY_DIPLO_DISCUSS_SORRY_NO_INTEREST");
			}
			break;
		case DIPLO_UI_STATE_CAUGHT_YOUR_SPY:
			Add(options, FROM_UI_DIPLO_EVENT_CAUGHT_YOUR_SPY_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_NOT_SORRY_FOR_SPY_CAUGHT");
			Add(options, FROM_UI_DIPLO_EVENT_CAUGHT_YOUR_SPY_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_SORRY_FOR_SPY_CAUGHT");
			break;
		case DIPLO_UI_STATE_KILLED_YOUR_SPY:
			Add(options, FROM_UI_DIPLO_EVENT_CAUGHT_YOUR_SPY_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_NOT_SORRY_FOR_SPY_KILLED");
			Add(options, FROM_UI_DIPLO_EVENT_CAUGHT_YOUR_SPY_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_SORRY_FOR_SPY_KILLED");
			break;
		case DIPLO_UI_STATE_KILLED_MY_SPY:
			Add(options, FROM_UI_DIPLO_EVENT_KILLED_MY_SPY_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_DONT_FORGIVE_SPYING");
			Add(options, FROM_UI_DIPLO_EVENT_KILLED_MY_SPY_RESPONSE, 0, "TXT_KEY_DIPLO_DISCUSS_FORGIVE_SPYING");
			break;
		case DIPLO_UI_STATE_STOP_CONVERSIONS:
			Add(options, FROM_UI_DIPLO_EVENT_STOP_CONVERSIONS, 0, "TXT_KEY_DIPLO_DISCUSS_DONT_STOP_CONVERSIONS");
			Add(options, FROM_UI_DIPLO_EVENT_STOP_CONVERSIONS, 0, "TXT_KEY_DIPLO_DISCUSS_STOP_CONVERSIONS");
			break;
		case DIPLO_UI_STATE_STOP_DIGGING:
			Add(options, FROM_UI_DIPLO_EVENT_STOP_DIGGING, 0, "TXT_KEY_DIPLO_DISCUSS_DONT_STOP_DIGGING");
			Add(options, FROM_UI_DIPLO_EVENT_STOP_DIGGING, 0, "TXT_KEY_DIPLO_DISCUSS_STOP_DIGGING");
			break;
		default:
			break;
		}
		return options;
	}

	// The remarks after a quarrel, where one of the two buttons only closes the screen
	bool IsRemark(DiploUIStateTypes eState)
	{
		return eState == DIPLO_UI_STATE_BLANK_DISCUSSION_MEAN_HUMAN || eState == DIPLO_UI_STATE_BLANK_DISCUSSION_MEAN_AI || eState == DIPLO_UI_STATE_AI_DECLARED_WAR;
	}

	// False when something else settled the question since the leader asked it
	bool StillMakesSense(const Question& question)
	{
		if (!GET_PLAYER(question.eLeader).isAlive() || AtWar(question.eLeader) != question.bAtWar)
			return false;
		const PlayerTypes eThird = (PlayerTypes)question.iData;
		switch (question.eState)
		{
		case DIPLO_UI_STATE_DISCUSS_I_ATTACKED_YOUR_MINOR_CIV:
		case DIPLO_UI_STATE_DISCUSS_I_BULLIED_YOUR_MINOR_CIV:
			return GET_PLAYER(eThird).isAlive() && GET_PLAYER(eThird).isMinorCiv() && GET_PLAYER(eThird).GetMinorCivAI()->IsProtectedByMajor(Me());
		case DIPLO_UI_STATE_DISCUSS_WORK_WITH_US:
			return !Mind(question.eLeader)->IsDoFAccepted(Me());
		case DIPLO_UI_STATE_DISCUSS_COOP_WAR:
			return GET_PLAYER(eThird).isAlive();
		case DIPLO_UI_STATE_DISCUSS_AI_REQUEST_DENOUNCE:
			return GET_PLAYER(eThird).isAlive() && !Mind(Me())->IsDenouncedPlayer(eThird);
		default:
			return true;
		}
	}

	void PushExpired(PlayerTypes eLeader, DiploUIStateTypes eState, const char* szWhat, const char* szEffect)
	{
		Push(MessageStart("diplomatic_expired", eLeader, eState) + ",\"what\":" + Quote(szWhat) + ",\"effect\":" + Quote(szEffect) + "}");
	}

	bool IsDemand(DiploUIStateTypes eState)
	{
		return eState == DIPLO_UI_STATE_TRADE_AI_MAKES_DEMAND;
	}

	bool IsRequest(DiploUIStateTypes eState)
	{
		return eState == DIPLO_UI_STATE_TRADE_AI_MAKES_REQUEST || eState == DIPLO_UI_STATE_TRADE_AI_MAKES_GENEROUS_OFFER;
	}

	void ExpireOffer(PlayerTypes eLeader, DiploUIStateTypes eState)
	{
		s_offers.erase(eLeader);
		if (!GET_PLAYER(eLeader).isAlive())
			return;
		GET_PLAYER(eLeader).GetDealAI()->DoTradeScreenClosed(true);
		if (AtWar(eLeader))
			return;
		if (IsDemand(eState))
			PushExpired(eLeader, eState, "demand", "You did not answer, which counts as a refusal.");
		else if (IsRequest(eState))
			PushExpired(eLeader, eState, eState == DIPLO_UI_STATE_TRADE_AI_MAKES_REQUEST ? "request" : "gift", "You did not answer, which counts as a refusal.");
		else
			PushExpired(eLeader, eState, "offer", "You did not answer. There is no deal.");
		PipeDiplomacy::RefuseOffer(eLeader, eState);
	}

	// --- What the player can say ---------------------------------------------------

	struct Topic
	{
		const char* szName;
		FromUIDiploEventTypes eEvent;
	};

	// The names that talk_to_leader takes. Peace has its own way through Talk().
	const Topic TOPICS[] =
	{
		{ "peace", FROM_UI_DIPLO_EVENT_HUMAN_NEGOTIATE_PEACE },
		{ "friendship", FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_WORK_WITH_US },
		{ "end_friendship", FROM_UI_DIPLO_EVENT_HUMAN_END_WORK_WITH_US_RESPONSE },
		{ "denounce", FROM_UI_DIPLO_EVENT_DENOUNCE },
		{ "stop_settling", FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_DONT_SETTLE },
		{ "stop_spying", FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_STOP_SPYING },
		{ "stop_converting", FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_STOP_SPREADING_RELIGION },
		{ "stop_digging", FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_STOP_DIGGING },
		{ "move_troops", FROM_UI_DIPLO_EVENT_HUMAN_MOVE_TROOPS_RESPONSE },
		{ "share_intrigue", FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_SHARE_INTRIGUE },
		{ "joint_war", FROM_UI_DIPLO_EVENT_COOP_WAR_OFFER },
		{ "ask_opinion", FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_SHARE_APPROACH },
	};
	const int NUM_TOPICS = sizeof(TOPICS) / sizeof(TOPICS[0]);

	bool IsAboutThird(FromUIDiploEventTypes eEvent)
	{
		return eEvent == FROM_UI_DIPLO_EVENT_COOP_WAR_OFFER || eEvent == FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_SHARE_APPROACH;
	}

	bool HasSpies(PlayerTypes ePlayer)
	{
		CvPlayerEspionage* pEspionage = GET_PLAYER(ePlayer).GetEspionage();
		for (size_t i = 0; pEspionage && i < pEspionage->m_aSpyList.size(); i++)
		{
			if (pEspionage->m_aSpyList[i].GetSpyState() != SPY_STATE_TERMINATED)
				return true;
		}
		return false;
	}

	// Whether the button is there, by the rules of DiscussionDialog.lua
	bool CanRaise(PlayerTypes eLeader, FromUIDiploEventTypes eEvent)
	{
		CvPlayerAI& kMe = GET_PLAYER(Me());
		CvPlayerAI& kLeader = GET_PLAYER(eLeader);
		CvDiplomacyAI* pLeader = kLeader.GetDiplomacyAI();
		CvDiplomacyAI* pMe = kMe.GetDiplomacyAI();
		switch (eEvent)
		{
		case FROM_UI_DIPLO_EVENT_HUMAN_NEGOTIATE_PEACE:
			return AtWar(eLeader) && GET_TEAM(kMe.getTeam()).canChangeWarPeace(kLeader.getTeam());
		case FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_WORK_WITH_US:
			return !pLeader->IsDoFAccepted(Me()) && !pLeader->IsDoFMessageTooSoon(Me());
		case FROM_UI_DIPLO_EVENT_HUMAN_END_WORK_WITH_US_RESPONSE:
			return pLeader->IsDoFAccepted(Me());
		case FROM_UI_DIPLO_EVENT_DENOUNCE:
			return !pLeader->IsDenounceMessageTooSoon(Me()) && !pMe->IsDenouncedPlayer(eLeader);
		case FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_DONT_SETTLE:
			return !pLeader->IsDontSettleMessageTooSoon(Me());
		case FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_STOP_SPYING:
			return !pLeader->IsStopSpyingMessageTooSoon(Me()) && HasSpies(eLeader);
		case FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_STOP_SPREADING_RELIGION:
			return !pLeader->IsPlayerAskedNotToConvert(Me()) &&
				(pMe->GetNegativeReligiousConversionPoints(eLeader) > 0 || kMe.GetReligions()->HasCreatedReligion() || kLeader.GetReligions()->HasCreatedReligion());
		case FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_STOP_DIGGING:
			return !pLeader->IsPlayerAskedNotToDig(Me()) && pMe->GetNegativeArchaeologyPoints(eLeader) > 0;
		case FROM_UI_DIPLO_EVENT_HUMAN_MOVE_TROOPS_RESPONSE:
			return !pLeader->IsTooSoonForMoveTroopsRequest(Me()) && pMe->CountAggressiveMilitaryScore(eLeader, false) >= 4;
		case FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_SHARE_INTRIGUE:
			return !AtWar(eLeader) && kMe.GetEspionage() && kMe.GetEspionage()->HasRecentIntrigueAbout(eLeader);
		default:
			return true;
		}
	}

	// The same for a topic that is about a third player
	bool CanRaiseAbout(PlayerTypes eLeader, FromUIDiploEventTypes eEvent, PlayerTypes eThird)
	{
		CvPlayerAI& kThird = GET_PLAYER(eThird);
		if (!IsMajor(eThird) || !kThird.isAlive() || kThird.getTeam() == GC.getGame().getActiveTeam() || kThird.getTeam() == GET_PLAYER(eLeader).getTeam())
			return false;
		if (!GET_TEAM(GC.getGame().getActiveTeam()).isHasMet(kThird.getTeam()) || !GET_TEAM(GET_PLAYER(eLeader).getTeam()).isHasMet(kThird.getTeam()))
			return false;
		return eEvent != FROM_UI_DIPLO_EVENT_COOP_WAR_OFFER || Mind(Me())->CanRequestCoopWar(eLeader, eThird);
	}

	bool CanTalkTo(PlayerTypes eLeader)
	{
		if (!IsMajor(eLeader))
			return false;
		CvPlayerAI& kLeader = GET_PLAYER(eLeader);
		return kLeader.isAlive() && !kLeader.isHuman() && kLeader.getTeam() != GC.getGame().getActiveTeam() &&
			GET_TEAM(GC.getGame().getActiveTeam()).isHasMet(kLeader.getTeam());
	}

	// What a click sends, without the trip over the network
	void Click(PlayerTypes eLeader, FromUIDiploEventTypes eEvent, int iArg1, int iArg2)
	{
		GC.getGame().DoUIDiploEventHook(eEvent, eLeader, iArg1, iArg2);
		Mind(eLeader)->DoFromUIDiploEvent(Me(), eEvent, iArg1, iArg2);
	}

	// A person would now fill in the trade screen. The leader makes the terms instead, and they are an offer like any other.
	bool OfferPeaceTerms(PlayerTypes eLeader)
	{
		if (!Mind(eLeader)->IsWantsPeaceWithPlayer(Me()))
			return false;
		CvDeal deal(eLeader, Me());
		deal.SetDuration(GC.getGame().GetDealDuration());
		if (!GET_PLAYER(eLeader).GetDealAI()->IsOfferPeace(Me(), &deal, true) || deal.GetNumItems() <= 0)
			return false;
		const char* szText = Mind(eLeader)->GetDiploStringForMessage(DIPLO_MESSAGE_PEACE_OFFER);
		PipeDiplomacy::Offer(eLeader, deal, DIPLO_UI_STATE_TRADE_AI_MAKES_OFFER, szText, LEADERHEAD_ANIM_POSITIVE);
		return true;
	}
}

void PipeDiplomacy::Say(PlayerTypes eLeader, DiploUIStateTypes eState, const char* szMessage, LeaderheadAnimationTypes eAnimation, int iData)
{
	std::ostringstream os;
	os << SpokenStart(eLeader, eState, szMessage, eAnimation);
	if (iData != -1)
		os << ",\"data1\":" << iData;

	const std::vector<AnswerOption> options = Answers(eLeader, eState, iData);
	if (!options.empty())
	{
		Question question;
		question.iID = ++s_iLastQuestion;
		question.eLeader = eLeader;
		question.eState = eState;
		question.iData = iData;
		question.iTurn = GC.getGame().getGameTurn();
		question.bAtWar = AtWar(eLeader);
		s_questions.push_back(question);

		os << ",\"question_id\":" << question.iID << ",\"answers\":[";
		for (size_t i = 0; i < options.size(); i++)
		{
			os << (i > 0 ? "," : "") << "{\"answer\":" << options[i].iAnswer << ",\"text\":" << Quote(options[i].text);
			if (!options[i].note.empty())
				os << ",\"note\":" << Quote(options[i].note);
			os << "}";
		}
		os << "],\"no_answer\":" << Quote(IsRemark(eState) ? "the same as answer 1" : "you promise nothing and refuse nothing");
	}
	os << "}";
	Push(os.str());
}

void PipeDiplomacy::Offer(PlayerTypes eLeader, const CvDeal& deal, DiploUIStateTypes eState, const char* szMessage, LeaderheadAnimationTypes eAnimation)
{
	// A person has to close one trade screen before the next one opens
	std::map<PlayerTypes, OpenOffer>::iterator it = s_offers.find(eLeader);
	if (it != s_offers.end())
	{
		const DiploUIStateTypes eOldState = it->second.eState;
		if (IsOpen(it->second.iTurn))
			ExpireOffer(eLeader, eOldState);
	}

	OpenOffer& offer = s_offers[eLeader];
	offer.deal = deal;
	offer.deal.SetFromPlayer(eLeader);
	offer.deal.SetToPlayer(Me());
	offer.eState = eState;
	offer.iTurn = GC.getGame().getGameTurn();

	const char* szNoAnswer = (IsDemand(eState) || IsRequest(eState)) ? "counts as a refusal" : "no deal";
	Push(SpokenStart(eLeader, eState, szMessage, eAnimation) + ",\"deal\":" + DealJson(offer.deal) + ",\"no_answer\":" + Quote(szNoAnswer) + "}");
}

CvDeal* PipeDiplomacy::GetOffer(PlayerTypes eLeader, DiploUIStateTypes& eState)
{
	std::map<PlayerTypes, OpenOffer>::iterator it = s_offers.find(eLeader);
	if (it == s_offers.end() || !IsOpen(it->second.iTurn))
		return NULL;
	eState = it->second.eState;
	return &it->second.deal;
}

void PipeDiplomacy::RemoveOffer(PlayerTypes eLeader)
{
	s_offers.erase(eLeader);
}

void PipeDiplomacy::RefuseOffer(PlayerTypes eLeader, DiploUIStateTypes eState)
{
	if (IsDemand(eState))
		Click(eLeader, FROM_UI_DIPLO_EVENT_DEMAND_HUMAN_REFUSAL, 0, 0);
	else if (IsRequest(eState))
		Click(eLeader, FROM_UI_DIPLO_EVENT_REQUEST_HUMAN_REFUSAL, 0, 0);
}

void PipeDiplomacy::Expire()
{
	const int iTurn = GC.getGame().getGameTurn();

	// A refusal can bring new questions, so take the old ones out first
	std::list<Question> old;
	for (std::list<Question>::iterator it = s_questions.begin(); it != s_questions.end();)
	{
		std::list<Question>::iterator current = it++;
		if (!IsOpen(current->iTurn))
			old.splice(old.end(), s_questions, current);
	}
	for (std::list<Question>::const_iterator it = old.begin(); it != old.end(); ++it)
	{
		if (it->iTurn < iTurn && !IsRemark(it->eState) && StillMakesSense(*it))
			PushExpired(it->eLeader, it->eState, "question", "You did not answer. You promised nothing and refused nothing.");
	}

	std::vector<std::pair<PlayerTypes, DiploUIStateTypes> > offers;
	for (std::map<PlayerTypes, OpenOffer>::iterator it = s_offers.begin(); it != s_offers.end();)
	{
		std::map<PlayerTypes, OpenOffer>::iterator current = it++;
		if (IsOpen(current->second.iTurn))
			continue;
		if (current->second.iTurn < iTurn)
			offers.push_back(std::make_pair(current->first, current->second.eState));
		else
			s_offers.erase(current); // from a game that is no longer loaded
	}
	for (size_t i = 0; i < offers.size(); i++)
		ExpireOffer(offers[i].first, offers[i].second);
}

std::string PipeDiplomacy::Answer(int iQuestion, int iAnswer)
{
	std::list<Question>::iterator it = s_questions.begin();
	while (it != s_questions.end() && it->iID != iQuestion)
		++it;
	if (it == s_questions.end() || !IsOpen(it->iTurn))
		return Refused("NO_QUESTION", "No leader is waiting for an answer to this question");
	const Question question = *it;
	if (!StillMakesSense(question))
	{
		s_questions.erase(it);
		return Refused("QUESTION_GONE", "The situation changed since the leader asked, so the question no longer stands");
	}

	const std::vector<AnswerOption> options = Answers(question.eLeader, question.eState, question.iData);
	if (iAnswer < 1 || iAnswer > static_cast<int>(options.size()))
	{
		std::ostringstream os;
		os << "answer has to be a number from 1 to " << options.size();
		return Refused("INVALID_PARAMS", os.str());
	}

	s_questions.erase(it);
	const AnswerOption& option = options[iAnswer - 1];
	if (option.eEvent != NO_FROM_UI_DIPLO_EVENT)
		Click(question.eLeader, option.eEvent, iAnswer, option.iArg2);
	return ",\"success\":true,\"answered\":" + Quote(option.text);
}

std::string PipeDiplomacy::Topics(PlayerTypes eLeader)
{
	std::ostringstream names;
	std::ostringstream thirds;
	bool bFirst = true;
	for (int i = 0; CanTalkTo(eLeader) && i < NUM_TOPICS; i++)
	{
		const Topic& topic = TOPICS[i];
		if (!CanRaise(eLeader, topic.eEvent))
			continue;
		if (IsAboutThird(topic.eEvent))
		{
			std::ostringstream ids;
			for (int j = 0; j < MAX_MAJOR_CIVS; j++)
			{
				if (CanRaiseAbout(eLeader, topic.eEvent, (PlayerTypes)j))
					ids << (ids.str().empty() ? "" : ",") << j;
			}
			if (ids.str().empty())
				continue;
			thirds << ",\"" << topic.szName << "_about\":[" << ids.str() << "]";
		}
		names << (bFirst ? "" : ",") << "\"" << topic.szName << "\"";
		bFirst = false;
	}
	return ",\"topics\":[" + names.str() + "]" + thirds.str();
}

std::string PipeDiplomacy::Talk(PlayerTypes eLeader, const std::string& topic, PlayerTypes eAbout)
{
	if (!CanTalkTo(eLeader))
		return Refused("CANNOT_TALK", "player_id has to be an AI leader that you have met");
	int i = 0;
	while (i < NUM_TOPICS && topic != TOPICS[i].szName)
		i++;
	if (i == NUM_TOPICS)
		return Refused("INVALID_PARAMS", "Unknown topic: " + topic);

	const FromUIDiploEventTypes eEvent = TOPICS[i].eEvent;
	if (!CanRaise(eLeader, eEvent))
		return Refused("TOPIC_NOT_AVAILABLE", "You cannot bring this up with them now. get_diplomacy lists the topics.");

	int iArg1 = 0;
	int iArg2 = 0;
	if (IsAboutThird(eEvent))
	{
		if (!IsMajor(eAbout) || !CanRaiseAbout(eLeader, eEvent, eAbout))
			return Refused("INVALID_PARAMS", "This topic needs a third player, and get_diplomacy lists the ones it works for");
		iArg1 = eAbout;
		iArg2 = -1;
	}
	else if (eEvent == FROM_UI_DIPLO_EVENT_HUMAN_DISCUSSION_SHARE_INTRIGUE)
	{
		IntrigueNotificationMessage* pIntrigue = GET_PLAYER(Me()).GetEspionage()->GetRecentIntrigueInfo(eLeader);
		if (!pIntrigue)
			return Refused("TOPIC_NOT_AVAILABLE", "You have no news for them");
		iArg1 = pIntrigue->m_eSourcePlayer;
		iArg2 = pIntrigue->m_iIntrigueType;
	}

	if (eEvent != FROM_UI_DIPLO_EVENT_HUMAN_NEGOTIATE_PEACE)
		Click(eLeader, eEvent, iArg1, iArg2);
	else if (!OfferPeaceTerms(eLeader))
	{
		// The leader says no. The one exception: a wish for peace without terms to offer.
		if (Mind(eLeader)->IsWantsPeaceWithPlayer(Me()))
			return Refused("NO_TERMS", "They want peace, but no treaty is possible now");
		Click(eLeader, eEvent, 0, 0);
	}
	return ",\"success\":true";
}

std::string PipeDiplomacy::TestStatement(PlayerTypes eLeader, int iStatement, PlayerTypes eAbout)
{
	if (getenv("CIV_LLM_TEST") == NULL)
		return Refused("TEST_ONLY", "This command works only in a game that was started for tests");
	if (!CanTalkTo(eLeader) || iStatement < 0 || iStatement >= NUM_DIPLO_STATEMENT_TYPES)
		return Refused("INVALID_PARAMS", "player_id has to be an AI leader that you have met, and statement a DiploStatementTypes value");

	// The statements that come with a deal get a small one
	CvDeal deal(eLeader, Me());
	deal.SetDuration(GC.getGame().GetDealDuration());
	switch (iStatement)
	{
	case DIPLO_STATEMENT_DEMAND:
	case DIPLO_STATEMENT_REQUEST:
		deal.AddGoldTrade(Me(), 1);
		break;
	case DIPLO_STATEMENT_GENEROUS_OFFER:
	case DIPLO_STATEMENT_LUXURY_TRADE:
		deal.AddGoldTrade(eLeader, 1);
		break;
	default:
		break;
	}
	Mind(eLeader)->DoSendStatementToPlayer(Me(), (DiploStatementTypes)iStatement, eAbout, &deal);
	return ",\"success\":true";
}
