#pragma once

// Profiler module
//
// A Profiler can have multiple ProfilerProbes
//
// A ProfilerProbe has a set of metrics measures in us: Min Value, Max Value, Current value, Average value
//
// The average value is calculated from a running average which can be set in the ProfilerProbe constructor along with the span
//
// Values can be logged to CDC via LogProbes()
//
// Values can be displayed as an overlay when called at the end of Render() using DisplayProbeOverlay()
//
// For examples of use and setup please see the profiler-test example.

#include <algorithm>
#include <string>
#include <vector>

#include "running_average.hpp"
#include "graphics/surface.hpp"


namespace blit
{
/// @brief Measures how long a section of code takes, in microseconds, and keeps the minimum, latest,
/// average and maximum. Create probes with Profiler::add_probe().
class ProfilerProbe
{
public:
	/// @brief The probe's measurements in microseconds.
	struct Metrics
	{
		/// @brief Read a measurement by DisplayMetric index: 0 min, 1 latest, 2 average, 3 max; 0 for other indices.
		uint32_t operator[] (std::size_t i)
		{
			if(i==0)
				return uMinElapsedUs;
			if(i==1)
				return uElapsedUs;
			if(i==2)
				return uAvgElapsedUs;
			if(i==3)
				return uMaxElapsedUs;

			return 0;
		}

		/// @brief Start with no measurements.
		Metrics()
		{
			clear();
		}

		/// @brief Forget all measurements.
		void clear()
		{
			uElapsedUs		= 0;
			uMinElapsedUs = UINT32_MAX;
			uMaxElapsedUs = 0;
			uAvgElapsedUs = 0;
		}

		/// @brief The latest measurement.
		uint32_t uElapsedUs;
		/// @brief The shortest measurement since the last clear (UINT32_MAX before the first).
		uint32_t uMinElapsedUs;
		/// @brief The longest measurement since the last clear.
		uint32_t uMaxElapsedUs;
		/// @brief The running average, or the latest measurement when the probe has no running average.
		uint32_t uAvgElapsedUs;
	};


	/// @brief Create a probe. Profiler::add_probe() is the usual way to make one.
	/// @param pszName Label shown in the overlay and log; the string must outlive the probe.
	/// @param uRunningAverageSize How many samples the running average covers; 0 disables it.
	/// @param uRunningAverageSpan Add one sample to the average every this many measurements.
	ProfilerProbe(const char *pszName, uint32_t uRunningAverageSize = 0, uint32_t uRunningAverageSpan = 1) : m_pszName(pszName), m_uStartUs(0), m_metrics(), m_pRunningAverage(nullptr), m_uGraphTimeUs(20000)
	{
		if(uRunningAverageSize)
		{
			m_pRunningAverage = new RunningAverage<float>(uRunningAverageSize);
			if(uRunningAverageSpan == 0)
				m_uRunningAverageSpan = 1;
			else
				m_uRunningAverageSpan = uRunningAverageSpan;

			m_uRunningAverageSpanIndex = m_uRunningAverageSpan-1;
		}
	};

	/// @brief Free the probe's running average.
	~ProfilerProbe()
	{
		delete m_pRunningAverage;
	}
	ProfilerProbe(const ProfilerProbe &) = delete;
	ProfilerProbe &operator=(const ProfilerProbe &) = delete;

	/// @brief Start a measurement.
	void start();

	/// @brief Forget all measurements, including the running average if the probe has one.
	void clear()
	{
		if(m_pRunningAverage)
			m_pRunningAverage->reset();
		m_metrics.clear();
		m_uStartUs = 0;
	}

	/// @brief End the current measurement and update the metrics. Does nothing before the first start().
	/// @param bRestart Start the next measurement immediately.
	/// @return The measured time in microseconds.
	uint32_t store_elapsed_us(bool bRestart = false);

	/// @brief Read the measurements.
	/// @return The probe's metrics.
	const Metrics &elapsed_metrics()
	{
		return m_metrics;
	}

	/// @brief The probe's label.
	/// @return The name given at creation.
	const char *name()
	{
		return m_pszName;
	}

	/// @brief The running average, if the probe has one.
	/// @return The average, or nullptr when created without one.
	const RunningAverage<float> *get_running_average()
	{
		return m_pRunningAverage;
	}

	/// @brief Set the time that fills the probe's graph bar.
	/// @param uGraphTimeUs Microseconds for a full bar.
	void set_graph_time_us(uint32_t uGraphTimeUs)
	{
		m_uGraphTimeUs = uGraphTimeUs;
	}

	/// @brief Scale the graph bar so the longest measurement fills it.
	void set_graph_time_us_to_max()
	{
		m_uGraphTimeUs = m_metrics.uMaxElapsedUs;
	}

	/// @brief The time that fills the probe's graph bar.
	/// @return Microseconds for a full bar.
	uint32_t get_graph_time_us()
	{
		return m_uGraphTimeUs;
	}

private:
	const char 						*m_pszName;
	uint32_t							m_uStartUs;
	Metrics								m_metrics;
	RunningAverage<float> *m_pRunningAverage;
	uint32_t							m_uRunningAverageSpan;
	uint32_t							m_uRunningAverageSpanIndex;
	uint32_t							m_uGraphTimeUs;
};


/// @brief Times the enclosing scope: starts a probe on construction and stores the measurement on destruction.
class ScopedProfilerProbe
{
public:
	/// @brief Start timing.
	/// @param pProbe The probe to measure into; must outlive this object.
	explicit ScopedProfilerProbe (ProfilerProbe  *pProbe)
	: m_pProbe(pProbe)
	{
		m_pProbe->start();
	}

	/// @brief Stop timing and store the measurement.
	~ScopedProfilerProbe ()
	{
		m_pProbe->store_elapsed_us();
	}
	ScopedProfilerProbe ( ScopedProfilerProbe & ) = delete;
	void operator = ( ScopedProfilerProbe & ) = delete;

private:
	ProfilerProbe				*m_pProbe;
};


/// @brief A set of ProfilerProbes with an on-screen overlay and a text log.
///
/// Create probes with add_probe(), time code with ProfilerProbe::start() and store_elapsed_us() (or a
/// ScopedProfilerProbe), then call display_probe_overlay() at the end of render() or log_probes() to print.
/// Probes are allocated on the heap and owned by the profiler: remove_probe() or the profiler's destructor frees them.
class Profiler
{
public:
	/// @brief The list of probes.
	using ProfilerProbes = std::vector<ProfilerProbe *>;
	/// @brief The four measurements a probe keeps.
	enum DisplayMetric {dmMin, dmCur, dmAvg, dmMax};


	/// @brief How one metric appears in the overlay.
	struct GraphElement
	{
		/// @brief Green, with no label and no bar.
		GraphElement(): color(Pen(0,255,0)) {};

		/// @brief Show the metric's value as text.
		bool			bDisplayLabel = false;
		/// @brief Draw the metric as a bar.
		bool			bDisplayGraph = false;
		/// @brief Bar colour.
		Pen				color;
	};



	/// @brief Create a profiler. Its overlay defaults to 160x120 and shows only the latest value.
	/// @param uRunningAverageSize Running average length for probes made by add_probe(name); 0 disables averages.
	/// @param uRunningAverageSpan Add one sample to each average every this many measurements.
	Profiler(uint32_t uRunningAverageSize = 0, uint32_t uRunningAverageSpan = 1);
	/// @brief Free every probe.
	virtual ~Profiler();
	Profiler(const Profiler &) = delete;
	Profiler &operator=(const Profiler &) = delete;

	/// @brief Create a probe using the profiler's running average settings.
	/// @param pszName Label for the overlay and log; the string must outlive the profiler.
	/// @return The new probe, owned by the profiler.
	ProfilerProbe *add_probe(const char *pszName);
	/// @brief Create a probe with its own running average settings.
	/// @param pszName Label for the overlay and log; the string must outlive the profiler.
	/// @param uRunningAverageSize How many samples the running average covers; 0 disables it.
	/// @param uRunningAverageSpan Add one sample to the average every this many measurements.
	/// @return The new probe, owned by the profiler.
	ProfilerProbe *add_probe(const char *pszName,  uint32_t uRunningAverageSize, uint32_t uRunningAverageSpan=1);
	/// @brief Detach a probe from the profiler and free it. Pointers to it are invalid afterwards.
	/// Does nothing if the probe does not belong to this profiler.
	/// @param pProbe The probe, as returned by add_probe().
	void					remove_probe(ProfilerProbe *pProbe);
	/// @brief Call ProfilerProbe::start() on every probe.
	void					start_all_probes();
	/// @brief Call ProfilerProbe::clear() on every probe.
    void					clear_all_probes();

	/// @brief Print one line per probe (name, min, latest, average and max in microseconds) with debugf().
	void					log_probes();

	/// @brief Count the probes.
	/// @return The number of probes added.
	size_t        get_probe_count();
	/// @brief Count the overlay pages.
	/// @return Pages needed to show every probe at the current rows per page.
	size_t        get_page_count();

	/// @brief Set the overlay size, usually the screen size. Also resets rows per page.
	/// @param uWidth Width in pixels.
	/// @param uHeight Height in pixels.
	void 					set_display_size(uint16_t uWidth, uint32_t uHeight);
	/// @brief Set the time that fills a graph bar.
	/// @param uTimeUs Microseconds for a full bar (default 20000).
	void					set_graph_time(uint32_t uTimeUs);
	/// @brief Set how many probes each overlay page shows.
	/// @param uRows Rows per page; must not be 0.
	void					set_rows(uint8_t uRows);
	/// @brief Set the overlay background opacity.
	/// @param uAlpha 0 (transparent) to 255 (opaque); default 160.
	void					set_alpha(uint8_t uAlpha);
	/// @brief Draw one page of the overlay to blit::screen. Call it at the end of render().
	/// @param uPage Page number starting at 1 (larger numbers show the last page); 0 draws nothing.
	void					display_probe_overlay(uint8_t uPage);
	/// @brief Show or hide each probe's recent samples (from its running average) as a trace; probes without a running average show none.
	/// @param bDisplayHistory true to show the history.
	/// @param color Trace colour.
	void					display_history(bool bDisplayHistory, Pen color = Pen(0,255,0));

	/// @brief Choose how one metric appears in the overlay.
	/// @param metric Which metric.
	/// @param bDisplayLabel Show its value as text.
	/// @param bDisplayGraph Draw it as a bar.
	/// @param color Bar colour.
	void 					setup_graph_element(DisplayMetric metric, bool bDisplayLabel, bool bDisplayGraph, Pen color);
	/// @brief Access one metric's overlay settings.
	/// @param metric Which metric.
	/// @return The settings, which can be changed in place.
	GraphElement  &get_graph_element(DisplayMetric metric);

private:
	static const char *g_pszMetricNames[];

	ProfilerProbes	m_probes;
	GraphElement    m_graphElements[dmMax+1];

	uint16_t				m_uWidth;
	uint16_t				m_uHeight;
	uint16_t				m_uRows;
	int32_t				  	m_uGraphTimeUs;
	uint32_t				m_uRunningAverageSize;
	uint32_t				m_uRunningAverageSpan;
	uint16_t				m_uRowHeight;
	uint16_t				m_uBorder;
	uint16_t				m_uHeaderSize;
	uint8_t					m_uAlpha;
	bool					m_bDisplayHistory;
	Pen						m_historyColor;

};
}; // namespace
