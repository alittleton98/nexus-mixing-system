#pragma once

#ifndef NEXUSNETWORK_API
#ifdef NEXUS_NETWORK_STATIC
#define NEXUSNETWORK_API
#elif defined(NEXUS_NETWORK_EXPORT)
#define NEXUSNETWORK_API __declspec(dllexport)
#else
#define NEXUSNETWORK_API __declspec(dllimport)
#endif
#endif

namespace nms::network
{
	// Public interface for nms_network
	const char* LibraryName();
}
