// GameStatePipe.cpp - Threaded TCP link to the Game Server

#include "CvGameCoreDLLPCH.h"
#include "GameStatePipe.h"
#include "CvGame.h"

#include <cstdarg>
#include <sstream>

#if defined(_WIN32)

// Winsock 1.1 is enough, and unlike winsock2.h it can come after <windows.h>
#include <winsock.h>
#pragma comment(lib, "ws2_32.lib")

// Shell API for log path
#ifndef CSIDL_PERSONAL
#define CSIDL_PERSONAL 0x0005
#endif
#ifndef CSIDL_FLAG_CREATE
#define CSIDL_FLAG_CREATE 0x8000
#endif
#ifndef SHGFP_TYPE_CURRENT
#define SHGFP_TYPE_CURRENT 0
#endif
extern "C" __declspec(dllimport) HRESULT __stdcall SHGetFolderPathA(HWND hwnd, int csidl, HANDLE hToken, DWORD dwFlags, LPSTR pszPath);
extern "C" __declspec(dllimport) int __stdcall SHCreateDirectoryExA(HWND hwnd, LPCSTR pszPath, const SECURITY_ATTRIBUTES* psd);

// Window API for subclassing
#ifndef WM_USER
#define WM_USER 0x0400
#endif
#ifndef GWLP_WNDPROC
#define GWLP_WNDPROC (-4)
#endif

typedef LRESULT (CALLBACK* WNDPROC)(HWND, UINT, WPARAM, LPARAM);
typedef BOOL (CALLBACK* WNDENUMPROC)(HWND, LPARAM);

extern "C" __declspec(dllimport) BOOL __stdcall EnumWindows(WNDENUMPROC lpEnumFunc, LPARAM lParam);
extern "C" __declspec(dllimport) int __stdcall GetClassNameA(HWND hWnd, LPSTR lpClassName, int nMaxCount);
extern "C" __declspec(dllimport) int __stdcall GetWindowTextA(HWND hWnd, LPSTR lpString, int nMaxCount);
extern "C" __declspec(dllimport) BOOL __stdcall IsWindowVisible(HWND hWnd);
extern "C" __declspec(dllimport) HWND __stdcall GetParent(HWND hWnd);
extern "C" __declspec(dllimport) LONG __stdcall SetWindowLongA(HWND hWnd, int nIndex, LONG dwNewLong);
extern "C" __declspec(dllimport) LRESULT __stdcall CallWindowProcA(WNDPROC lpPrevWndFunc, HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
extern "C" __declspec(dllimport) LRESULT __stdcall DefWindowProcA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);
extern "C" __declspec(dllimport) BOOL __stdcall PostMessageA(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);

// On 32-bit, SetWindowLongPtrA is a macro for SetWindowLongA
#define SetWindowLongPtrA(hWnd, nIndex, dwNewLong) SetWindowLongA(hWnd, nIndex, (LONG)(dwNewLong))

//------------------------------------------------------------------------------
// Configuration
//------------------------------------------------------------------------------
namespace
{
	const char* SERVER_ADDRESS = "127.0.0.1";
	const char* PORT_VARIABLE = "CIV_LLM_PORT";
	const unsigned short DEFAULT_PORT = 8770;
	const char* LOG_DIR = "\\My Games\\Sid Meier's Civilization 5\\Logs\\LLMCiv";
	const char* LOG_FILE = "\\game_state_pipe.log";
	const DWORD PIPE_BUFFER_SIZE = 4096;
	const DWORD CONNECT_RETRY_MS = 1000;  // Wait between connection attempts
	const DWORD READ_TIMEOUT_MS = 100;    // Short timeout for responsive shutdown
	const int SEND_TIMEOUT_MS = 5000;     // A server that stops reading must not freeze the game
	const DWORD HEARTBEAT_INTERVAL_MS = 5000;  // Send heartbeat every 5 seconds
}

//------------------------------------------------------------------------------
// Logging
//------------------------------------------------------------------------------
namespace
{
	std::string BuildLogPath()
	{
		char docsPath[MAX_PATH] = {0};
		if (FAILED(SHGetFolderPathA(NULL, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, NULL, SHGFP_TYPE_CURRENT, docsPath)))
		{
			return std::string();
		}

		std::string directory = std::string(docsPath) + LOG_DIR;
		SHCreateDirectoryExA(NULL, directory.c_str(), NULL);
		return directory + LOG_FILE;
	}

	void LogMessage(const char* format, ...)
	{
		static std::string s_logPath = BuildLogPath();
		if (s_logPath.empty())
		{
			return;
		}

		char messageBuffer[1024];
		va_list args;
		va_start(args, format);
		_vsnprintf_s(messageBuffer, _TRUNCATE, format, args);
		va_end(args);

		SYSTEMTIME st;
		GetLocalTime(&st);
		char timestamp[64];
		_snprintf_s(timestamp, _TRUNCATE, "%04u-%02u-%02u %02u:%02u:%02u.%03u ",
		            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

		std::string finalMessage = std::string(timestamp) + messageBuffer + "\r\n";

		HANDLE hFile = CreateFileA(s_logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		if (hFile != INVALID_HANDLE_VALUE)
		{
			DWORD written = 0;
			WriteFile(hFile, finalMessage.c_str(), static_cast<DWORD>(finalMessage.size()), &written, NULL);
			CloseHandle(hFile);
		}
	}
}

//------------------------------------------------------------------------------
// PipeJson namespace implementation
//------------------------------------------------------------------------------
namespace PipeJson
{
	std::string Escape(const std::string& value)
	{
		std::string escaped;
		escaped.reserve(value.size());
		for (size_t i = 0; i < value.size(); ++i)
		{
			char ch = value[i];
			switch (ch)
			{
			case '\\': escaped.append("\\\\"); break;
			case '\"': escaped.append("\\\""); break;
			case '\n': escaped.append("\\n"); break;
			case '\r': escaped.append("\\r"); break;
			case '\t': escaped.append("\\t"); break;
			default: escaped.push_back(ch); break;
			}
		}
		return escaped;
	}

	std::string GetString(const std::string& json, const char* key)
	{
		// Simple JSON string extraction - looks for "key":"value" or "key": "value"
		std::string searchKey = std::string("\"") + key + "\"";
		size_t keyPos = json.find(searchKey);
		if (keyPos == std::string::npos) return "";

		size_t colonPos = json.find(':', keyPos + searchKey.size());
		if (colonPos == std::string::npos) return "";

		size_t valueStart = json.find('\"', colonPos);
		if (valueStart == std::string::npos) return "";
		valueStart++;

		size_t valueEnd = valueStart;
		while (valueEnd < json.size())
		{
			if (json[valueEnd] == '\"' && (valueEnd == valueStart || json[valueEnd - 1] != '\\'))
			{
				break;
			}
			valueEnd++;
		}

		return json.substr(valueStart, valueEnd - valueStart);
	}

	int GetInt(const std::string& json, const char* key)
	{
		// Simple JSON integer extraction - looks for "key":value or "key": value
		std::string searchKey = std::string("\"") + key + "\"";
		size_t keyPos = json.find(searchKey);
		if (keyPos == std::string::npos) return -1;

		size_t colonPos = json.find(':', keyPos + searchKey.size());
		if (colonPos == std::string::npos) return -1;

		// Skip whitespace after colon
		size_t valueStart = colonPos + 1;
		while (valueStart < json.size() && (json[valueStart] == ' ' || json[valueStart] == '\t'))
		{
			valueStart++;
		}

		if (valueStart >= json.size()) return -1;

		// Find the end of the number (comma, }, ], or whitespace)
		size_t valueEnd = valueStart;
		bool hasDigits = false;
		bool isNegative = false;
		
		if (json[valueEnd] == '-')
		{
			isNegative = true;
			valueEnd++;
		}

		while (valueEnd < json.size())
		{
			char ch = json[valueEnd];
			if (ch >= '0' && ch <= '9')
			{
				hasDigits = true;
				valueEnd++;
			}
			else if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r')
			{
				break;
			}
			else
			{
				// Invalid character in number
				return -1;
			}
		}

		if (!hasDigits) return -1;

		std::string numStr = json.substr(valueStart, valueEnd - valueStart);
		return atoi(numStr.c_str());
	}

	bool HasKey(const std::string& json, const char* key)
	{
		std::string searchKey = std::string("\"") + key + "\"";
		return json.find(searchKey) != std::string::npos;
	}
}

//------------------------------------------------------------------------------
// CommandQueue implementation
//------------------------------------------------------------------------------
CommandQueue::CommandQueue()
{
	InitializeCriticalSection(&m_cs);
	m_head = NULL;
	m_tail = NULL;
	m_count = 0;
}

CommandQueue::~CommandQueue()
{
	Clear();
	DeleteCriticalSection(&m_cs);
}

void CommandQueue::Push(const std::string& command)
{
	Node* node = new Node();
	node->command = command;
	node->next = NULL;

	EnterCriticalSection(&m_cs);

	if (m_tail)
	{
		m_tail->next = node;
		m_tail = node;
	}
	else
	{
		m_head = m_tail = node;
	}
	m_count++;

	LeaveCriticalSection(&m_cs);
}

bool CommandQueue::TryPop(std::string& outCommand)
{
	EnterCriticalSection(&m_cs);

	if (!m_head)
	{
		LeaveCriticalSection(&m_cs);
		return false;
	}

	Node* node = m_head;
	outCommand = node->command;
	m_head = node->next;
	if (!m_head)
	{
		m_tail = NULL;
	}
	m_count--;

	LeaveCriticalSection(&m_cs);

	delete node;
	return true;
}

bool CommandQueue::HasCommands() const
{
	// Simple read, no lock needed for volatile bool check
	return m_head != NULL;
}

void CommandQueue::Clear()
{
	EnterCriticalSection(&m_cs);

	while (m_head)
	{
		Node* next = m_head->next;
		delete m_head;
		m_head = next;
	}
	m_tail = NULL;
	m_count = 0;

	LeaveCriticalSection(&m_cs);
}

//------------------------------------------------------------------------------
// GameStatePipe implementation
//------------------------------------------------------------------------------

// Static instance pointer for WndProc access
GameStatePipe* GameStatePipe::s_pInstance = NULL;

GameStatePipe::GameStatePipe()
	: m_uiSocket(INVALID_SOCKET)
	, m_hThread(NULL)
	, m_hStopEvent(NULL)
	, m_bRunning(false)
	, m_bConnected(false)
	, m_bSentHello(false)
	, m_bSentInitialTurnStart(false)
	, m_dwLastHeartbeat(0)
	, m_hGameWnd(NULL)
	, m_pfnOriginalWndProc(0)
	, m_pGame(NULL)
	, m_dwDeferredSince(0)
	, m_bDeferredAgain(false)
{
	InitializeCriticalSection(&m_writeLock);
	WSADATA wsaData;
	WSAStartup(MAKEWORD(1, 1), &wsaData);
}

GameStatePipe::~GameStatePipe()
{
	Shutdown();
	WSACleanup();
	DeleteCriticalSection(&m_writeLock);
}

void GameStatePipe::Initialize(CvGame* pGame)
{
	if (m_bRunning)
	{
		LogMessage("GameStatePipe: Already running, skipping Initialize");
		return;
	}

	LogMessage("GameStatePipe: Initializing...");

	// Store game pointer and set static instance for WndProc
	m_pGame = pGame;
	s_pInstance = this;
	m_bSentInitialTurnStart = false;  // Reset so initial turn_start is sent on connect

	// Create stop event
	m_hStopEvent = CreateEvent(NULL, TRUE, FALSE, NULL);
	if (!m_hStopEvent)
	{
		LogMessage("GameStatePipe: Failed to create stop event, error=%lu", GetLastError());
		return;
	}

	m_bRunning = true;

	// Subclass the game window for command processing
	if (!SubclassGameWindow())
	{
		LogMessage("GameStatePipe: Warning - window subclassing failed, commands will only process during update()");
	}

	// Create pipe thread
	m_hThread = CreateThread(NULL, 0, PipeThreadProc, this, 0, NULL);
	if (!m_hThread)
	{
		LogMessage("GameStatePipe: Failed to create pipe thread, error=%lu", GetLastError());
		UnsubclassGameWindow();
		CloseHandle(m_hStopEvent);
		m_hStopEvent = NULL;
		m_bRunning = false;
		return;
	}

	LogMessage("GameStatePipe: Initialized successfully, thread started");
}

void GameStatePipe::Shutdown()
{
	if (!m_bRunning)
	{
		return;
	}

	LogMessage("GameStatePipe: Shutting down...");

	m_bRunning = false;

	// Signal thread to stop
	if (m_hStopEvent)
	{
		SetEvent(m_hStopEvent);
	}

	// Wait for thread to exit
	if (m_hThread)
	{
		WaitForSingleObject(m_hThread, 5000);  // Wait up to 5 seconds
		CloseHandle(m_hThread);
		m_hThread = NULL;
	}

	// Clean up stop event
	if (m_hStopEvent)
	{
		CloseHandle(m_hStopEvent);
		m_hStopEvent = NULL;
	}

	// Restore original window proc
	UnsubclassGameWindow();

	// Clear static instance
	s_pInstance = NULL;
	m_pGame = NULL;

	// Disconnect pipe
	DisconnectPipe();

	// Clear any pending commands
	m_commandQueue.Clear();

	LogMessage("GameStatePipe: Shutdown complete");
}

bool GameStatePipe::IsConnected() const
{
	return m_bConnected;
}

bool GameStatePipe::IsRunning() const
{
	return m_bRunning;
}

//------------------------------------------------------------------------------
// Window subclassing for main thread wakeup
//------------------------------------------------------------------------------

// Callback for EnumWindows to find the Civ5 game window
static BOOL CALLBACK FindCiv5WindowProc(HWND hWnd, LPARAM lParam)
{
	HWND* pResult = reinterpret_cast<HWND*>(lParam);
	char className[256] = {0};
	char windowTitle[256] = {0};

	GetClassNameA(hWnd, className, sizeof(className));
	GetWindowTextA(hWnd, windowTitle, sizeof(windowTitle));

	// Look for the main Civ5 window - check both class name patterns and window title
	// The game uses "wxWindowClassNR" as its window class
	if (strstr(className, "wxWindowClassNR") != NULL ||
	    strstr(windowTitle, "Civilization V") != NULL ||
	    strstr(windowTitle, "Sid Meier") != NULL)
	{
		// Make sure it's a visible top-level window
		if (IsWindowVisible(hWnd) && GetParent(hWnd) == NULL)
		{
			*pResult = hWnd;
			return FALSE;  // Stop enumeration
		}
	}

	return TRUE;  // Continue enumeration
}

bool GameStatePipe::SubclassGameWindow()
{
	LogMessage("GameStatePipe: Attempting to subclass game window...");

	// Find the game window
	m_hGameWnd = NULL;
	EnumWindows(FindCiv5WindowProc, reinterpret_cast<LPARAM>(&m_hGameWnd));

	if (!m_hGameWnd)
	{
		LogMessage("GameStatePipe: Could not find game window");
		return false;
	}

	char windowTitle[256] = {0};
	GetWindowTextA(m_hGameWnd, windowTitle, sizeof(windowTitle));
	LogMessage("GameStatePipe: Found game window: HWND=%p, Title='%s'", m_hGameWnd, windowTitle);

	// Subclass the window
	m_pfnOriginalWndProc = SetWindowLongPtrA(m_hGameWnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(SubclassWndProc));

	if (!m_pfnOriginalWndProc)
	{
		LogMessage("GameStatePipe: SetWindowLongPtr failed, error=%lu", GetLastError());
		m_hGameWnd = NULL;
		return false;
	}

	LogMessage("GameStatePipe: Window subclassed successfully, original WndProc=%p", m_pfnOriginalWndProc);
	return true;
}

void GameStatePipe::UnsubclassGameWindow()
{
	if (m_hGameWnd && m_pfnOriginalWndProc)
	{
		// Restore original window proc
		SetWindowLongPtrA(m_hGameWnd, GWLP_WNDPROC, m_pfnOriginalWndProc);
		LogMessage("GameStatePipe: Window unsubclassed, restored original WndProc");
	}

	m_hGameWnd = NULL;
	m_pfnOriginalWndProc = 0;
}

LRESULT CALLBACK GameStatePipe::SubclassWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	// Handle our custom message (for immediate wakeup via PostMessage)
	if (uMsg == WM_PIPE_COMMAND_READY)
	{
		if (s_pInstance && s_pInstance->m_pGame)
		{
			s_pInstance->ProcessCommands(*s_pInstance->m_pGame);
		}
		return 0;
	}

	// The link is up: send hello and, once per game load, turn_start and game_start
	if (uMsg == WM_PIPE_CONNECTED)
	{
		if (s_pInstance && s_pInstance->m_pGame)
		{
			s_pInstance->Greet(*s_pInstance->m_pGame);
		}
		return 0;
	}

	// Pass all other messages to the original window proc
	if (s_pInstance && s_pInstance->m_pfnOriginalWndProc)
	{
		return CallWindowProcA(reinterpret_cast<WNDPROC>(s_pInstance->m_pfnOriginalWndProc), hWnd, uMsg, wParam, lParam);
	}

	return DefWindowProcA(hWnd, uMsg, wParam, lParam);
}

void GameStatePipe::NotifyMainThread()
{
	if (m_hGameWnd)
	{
		PostMessageA(m_hGameWnd, WM_PIPE_COMMAND_READY, 0, 0);
	}
}

void GameStatePipe::Greet(CvGame& game)
{
	if (!m_bConnected || m_bSentHello)
	{
		return;
	}

	if (!WriteLine(game.GetHelloJson()))
	{
		return;
	}
	m_bSentHello = true;
	m_deferredCommand.clear();  // its request belonged to the old connection

	if (!m_bSentInitialTurnStart)
	{
		m_bSentInitialTurnStart = true;
		game.SendTurnStartToPipe();
		game.SendGameStartInfoToPipe();
		LogMessage("GameStatePipe: Sent hello, turn_start and game_start info after connection");
	}
}

void GameStatePipe::NotifyConnected()
{
	if (m_hGameWnd)
	{
		PostMessageA(m_hGameWnd, WM_PIPE_CONNECTED, 0, 0);
	}
}

//------------------------------------------------------------------------------
// Thread procedure
//------------------------------------------------------------------------------
DWORD WINAPI GameStatePipe::PipeThreadProc(LPVOID lpParam)
{
	GameStatePipe* pPipe = static_cast<GameStatePipe*>(lpParam);
	pPipe->PipeThreadMain();
	return 0;
}

void GameStatePipe::PipeThreadMain()
{
	LogMessage("GameStatePipe: Pipe thread started");

	while (m_bRunning)
	{
		// Try to connect if not connected
		if (!m_bConnected)
		{
			if (ConnectPipe())
			{
				LogMessage("GameStatePipe: Connected to Game Server");
				// Notify main thread to send hello
				NotifyConnected();
			}
			else
			{
				// Wait before retry, but check for shutdown
				if (WaitForSingleObject(m_hStopEvent, CONNECT_RETRY_MS) == WAIT_OBJECT_0)
				{
					break;  // Shutdown requested
				}
				continue;
			}
		}

		// Read from pipe
		if (!ReadFromPipe())
		{
			// Read failed, disconnect and retry
			DisconnectPipe();
		}
	}

	LogMessage("GameStatePipe: Pipe thread exiting");
}

bool GameStatePipe::ConnectPipe()
{
	unsigned short port = DEFAULT_PORT;
	char value[16] = {0};
	if (GetEnvironmentVariableA(PORT_VARIABLE, value, sizeof(value)) > 0 && atoi(value) > 0)
	{
		port = static_cast<unsigned short>(atoi(value));
	}

	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == INVALID_SOCKET)
	{
		LogMessage("GameStatePipe: socket failed, error=%d", WSAGetLastError());
		return false;
	}

	sockaddr_in address;
	ZeroMemory(&address, sizeof(address));
	address.sin_family = AF_INET;
	address.sin_port = htons(port);
	address.sin_addr.s_addr = inet_addr(SERVER_ADDRESS);

	if (connect(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
	{
		int error = WSAGetLastError();
		closesocket(s);
		// Only log occasionally to avoid spam
		static DWORD s_lastLogTime = 0;
		DWORD now = GetTickCount();
		if (now - s_lastLogTime > 10000)  // Log every 10 seconds
		{
			LogMessage("GameStatePipe: Game Server not available on port %u (error=%d), waiting...", port, error);
			s_lastLogTime = now;
		}
		return false;
	}

	// Messages are small and each one matters now, so do not wait to fill a packet
	BOOL bNoDelay = TRUE;
	setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&bNoDelay), sizeof(bNoDelay));
	int iSendTimeout = SEND_TIMEOUT_MS;
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&iSendTimeout), sizeof(iSendTimeout));

	m_bSentHello = false;
	m_uiSocket = s;
	m_bConnected = true;

	LogMessage("GameStatePipe: Connected to port %u with game_id=%u", port, CvPreGame::mapRandomSeed());
	return true;
}

void GameStatePipe::DisconnectPipe()
{
	// The write lock keeps the main thread from sending on a socket that is being closed
	EnterCriticalSection(&m_writeLock);
	if (m_uiSocket != INVALID_SOCKET)
	{
		closesocket(m_uiSocket);
		m_uiSocket = INVALID_SOCKET;
		m_bConnected = false;
		m_bSentHello = false;
		LogMessage("GameStatePipe: Disconnected from Game Server");
	}
	LeaveCriticalSection(&m_writeLock);
	m_readBuffer.clear();
}

bool GameStatePipe::ReadFromPipe()
{
	char buffer[PIPE_BUFFER_SIZE];

	// Wait for data with a short timeout, so the thread notices a shutdown
	fd_set readable;
	FD_ZERO(&readable);
	FD_SET(m_uiSocket, &readable);
	timeval timeout;
	timeout.tv_sec = 0;
	timeout.tv_usec = READ_TIMEOUT_MS * 1000;
	int ready = select(0, &readable, NULL, NULL, &timeout);
	if (ready == SOCKET_ERROR)
	{
		LogMessage("GameStatePipe: select failed, error=%d", WSAGetLastError());
		return false;
	}
	if (ready == 0)
	{
		return true;  // No data but still connected
	}

	int bytesRead = recv(m_uiSocket, buffer, sizeof(buffer), 0);
	if (bytesRead <= 0)
	{
		LogMessage("GameStatePipe: Game Server closed the link (recv=%d, error=%d)", bytesRead, bytesRead < 0 ? WSAGetLastError() : 0);
		return false;
	}

	// Append to buffer and process complete lines
	m_readBuffer.append(buffer, bytesRead);

	// Process complete lines (newline-delimited JSON)
	size_t newlinePos;
	while ((newlinePos = m_readBuffer.find('\n')) != std::string::npos)
	{
		std::string line = m_readBuffer.substr(0, newlinePos);
		m_readBuffer.erase(0, newlinePos + 1);

		// Trim trailing \r if present
		if (!line.empty() && line[line.size() - 1] == '\r')
		{
			line.erase(line.size() - 1);
		}

		if (!line.empty())
		{
			LogMessage("GameStatePipe: Received command: %s", line.c_str());
			m_commandQueue.Push(line);
			NotifyMainThread();  // Wake up main thread to process command
		}
	}

	return true;
}

//------------------------------------------------------------------------------
// Main thread operations
//------------------------------------------------------------------------------
void GameStatePipe::ProcessCommands(CvGame& game)
{
	// In case the window message for the new connection did not arrive
	Greet(game);

	// A command that had to wait goes first
	if (!m_deferredCommand.empty() && m_bConnected)
	{
		const std::string deferred = m_deferredCommand;
		m_bDeferredAgain = false;
		game.HandlePipeCommand(deferred);
		if (!m_bDeferredAgain)
		{
			m_deferredCommand.clear();
		}
	}

	// Process all queued commands
	std::string command;
	int processed = 0;
	const int MAX_COMMANDS_PER_FRAME = 10;  // Prevent blocking too long

	while (processed < MAX_COMMANDS_PER_FRAME && m_commandQueue.TryPop(command))
	{
		LogMessage("GameStatePipe: Processing command: %s", command.c_str());

		// Delegate to CvGame for actual command handling
		game.HandlePipeCommand(command);

		processed++;
	}

	// Check if we should send a heartbeat
	MaybeSendHeartbeat(game);
}

bool GameStatePipe::Defer(const std::string& command)
{
	const DWORD MAX_DEFER_MS = 5000;

	if (m_deferredCommand.empty())
	{
		m_deferredCommand = command;
		m_dwDeferredSince = GetTickCount();
	}
	else if (m_deferredCommand != command || GetTickCount() - m_dwDeferredSince >= MAX_DEFER_MS)
	{
		return false;
	}
	m_bDeferredAgain = true;
	return true;
}

void GameStatePipe::MaybeSendHeartbeat(CvGame& game)
{
	if (!m_bConnected)
		return;

	DWORD now = GetTickCount();

	// Handle tick count wraparound and initial state
	if (m_dwLastHeartbeat == 0 || (now - m_dwLastHeartbeat) >= HEARTBEAT_INTERVAL_MS)
	{
		m_dwLastHeartbeat = now;
		game.SendHeartbeatToPipe();
	}
}

bool GameStatePipe::SendMessage(const std::string& message)
{
	// Nothing may go out before hello. The server learns the current state from hello itself.
	return m_bSentHello && WriteLine(message);
}

bool GameStatePipe::WriteLine(const std::string& message)
{
	std::string payload = message;
	if (payload.empty() || payload[payload.size() - 1] != '\n')
	{
		payload.push_back('\n');
	}

	EnterCriticalSection(&m_writeLock);

	bool bSent = (m_uiSocket != INVALID_SOCKET);
	size_t offset = 0;
	while (bSent && offset < payload.size())
	{
		int sent = send(m_uiSocket, payload.c_str() + offset, static_cast<int>(payload.size() - offset), 0);
		if (sent == SOCKET_ERROR)
		{
			LogMessage("GameStatePipe: Send failed, error=%d", WSAGetLastError());
			// Part of the line may be out, so this connection is no use. The link thread reconnects.
			shutdown(m_uiSocket, 2);
			bSent = false;
		}
		else
		{
			offset += sent;
		}
	}

	LeaveCriticalSection(&m_writeLock);
	return bSent;
}

void GameStatePipe::Log(const char* format, ...)
{
	char buffer[1024];
	va_list args;
	va_start(args, format);
	_vsnprintf_s(buffer, _TRUNCATE, format, args);
	va_end(args);
	LogMessage("GameStatePipe: %s", buffer);
}

#else
// Non-Windows stubs

namespace PipeJson
{
	std::string Escape(const std::string& value) { return value; }
	std::string GetString(const std::string&, const char*) { return ""; }
	int GetInt(const std::string&, const char*) { return -1; }
	bool HasKey(const std::string&, const char*) { return false; }
}

CommandQueue::CommandQueue() {}
CommandQueue::~CommandQueue() {}
void CommandQueue::Push(const std::string&) {}
bool CommandQueue::TryPop(std::string&) { return false; }
bool CommandQueue::HasCommands() const { return false; }
void CommandQueue::Clear() {}

GameStatePipe::GameStatePipe() {}
GameStatePipe::~GameStatePipe() {}
void GameStatePipe::Initialize(CvGame*) {}
void GameStatePipe::Shutdown() {}
void GameStatePipe::ProcessCommands(CvGame&) {}
bool GameStatePipe::Defer(const std::string&) { return false; }
bool GameStatePipe::SendMessage(const std::string&) { return false; }
void GameStatePipe::Log(const char*, ...) {}
bool GameStatePipe::IsConnected() const { return false; }
bool GameStatePipe::IsRunning() const { return false; }

#endif
