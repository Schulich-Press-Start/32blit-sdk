#pragma once

#include <vector>

namespace blit
{
/// @brief The mean of the last `size` values added, kept in a ring buffer.
template<typename T>
class RunningAverage
{
public:
  /// @brief Storage for the samples.
  using Data = std::vector<T>;
	/// @brief Create an empty average.
	/// @param uSize How many recent values the average covers.
	RunningAverage(std::size_t uSize) : m_uSize(uSize), m_uIndex(0), m_average(0), m_bFull(false) {};

	/// @brief Read a stored sample, oldest first once the buffer is full.
	/// @param i Index below count().
	/// @return The sample.
	const T &operator[] (std::size_t i) const
	{
		std::size_t actualIndex = 0;

		if(m_bFull)
			actualIndex = ((m_uIndex + i) % m_uSize);
		else
			actualIndex = i;

		return m_data[actualIndex];
	}

	/// @brief Add a value, replacing the oldest once `size` values are stored.
	/// @param value The new sample.
	void add(T value)
	{
		if(m_bFull)
		{
			T removed = m_data[m_uIndex];
			m_data[m_uIndex] = value;
			m_average = m_average - (removed / m_uSize) + (value / m_uSize);
		}
		else
		{
			m_data.push_back(value);
			m_average = 0;
			for(std::size_t iD = 0; iD <= m_uIndex; iD++)
				m_average += m_data[iD]/(m_uIndex+1);
		}

		m_uIndex = (m_uIndex+1)%m_uSize;
		if(!m_bFull)
			m_bFull = m_data.size() == m_uSize;

	}

	/// @brief Fill the whole buffer with one value, so the average equals it and the buffer counts as full.
	/// @param value The value.
	void add_all(T value)
	{
		reset();
		m_data.assign(m_uSize, value);
		m_average = value;
		m_bFull = true;
	}

	/// @brief Remove every sample.
	void reset()
	{
		m_uIndex 	= 0;
		m_average = 0;
    	m_bFull   = false;
		m_data.clear();

	}

	/// @brief The current mean.
	/// @return The average of the stored samples, or 0 when empty.
	T average()
	{
		return m_average;
	}

	/// @brief Count the stored samples.
	/// @return Samples in storage, at most size().
	std::size_t data_count()
	{
		return m_data.size();
	}

	/// @brief Count the samples the average covers.
	/// @return Samples added so far, or size() once the buffer has filled.
	std::size_t count() const
	{
		std::size_t uCount;

		if(m_bFull)
			uCount = m_uSize;
		else
			uCount = m_uIndex;

		return uCount;
	}

	/// @brief The capacity given at construction.
	/// @return How many recent values the average covers.
	std::size_t size() const
	{
		return m_uSize;
	}


private:
	Data 				m_data;
	std::size_t m_uSize;
	std::size_t m_uIndex;
  T         	m_average;
  bool				m_bFull;
};
// namespace
}

