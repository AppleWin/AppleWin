#pragma once

#include <condition_variable>
#include <mutex>
#include <queue>
#include <thread>

namespace Printer
{
	struct PrintJob
	{
		std::vector<BYTE> data;	// as sent by the Apple II
		std::string name;		// file name, without path and extension
	};

	// Writes the print jobs to PDF files in a background thread
	class PrintSpooler
	{
	public:
		PrintSpooler() : m_stop(false) {}
		~PrintSpooler() { Shutdown(); }

		void Submit(const PrintJob& job);
		void Shutdown();	// waits for the jobs still in the queue

	private:
		void Run();

		std::thread m_thread;
		std::mutex m_mutex;
		std::condition_variable m_event;
		std::queue<PrintJob> m_jobs;
		bool m_stop;
	};
}
