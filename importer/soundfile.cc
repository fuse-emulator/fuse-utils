/* soundfile.cc: Convert PCM WAV files to lists of pulses
   Copyright (c) 2007-2008 Fredrick Meunier

   This program is free software; you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation; either version 2 of the License, or
   (at your option) any later version.

   This program is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License along
   with this program; if not, write to the Free Software Foundation, Inc.,
   51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

   Author contact information:

   E-mail: fredm@spamcop.net

*/

#include <memory>
#include <iostream>
#include <iomanip>
#include <sstream>

#include <vector>

#include "interpolator.h"
#include "schmitt.h"
#include "soundfile.h"

soundfile::soundfile( std::string filename, trigger* edge_detector,
                      double source_machine_hz, bool show_stats )
  : source_machine_hz(source_machine_hz), edge_detector(edge_detector)
{
  if( !edge_detector )
    throw audio2tape_exception("missing edge detector");

  amplitude_frequency_table.resize(256, 0);

  libspectrum_wav_reader *reader = NULL;
  size_t rate, length;
  if( libspectrum_wav_reader_open( &reader, filename.c_str(), &rate,
                                   &length ) ) {
    std::ostringstream err;
    err << "couldn't open WAV file '" << filename << "'";
    throw audio2tape_exception(err.str().c_str());
  }

  std::vector<libspectrum_byte> samples;
  try {
    if( !length )
      throw audio2tape_exception("Empty WAV file, nothing to convert");
    samples.resize( length );

    libspectrum_signed_word chunk[4096];
    for( size_t offset = 0; offset < length; ) {
      size_t count = length - offset;
      if( count > 4096 ) count = 4096;
      size_t frames;
      if( libspectrum_wav_reader_read( reader, chunk, count, &frames ) ||
          frames != count )
        throw audio2tape_exception("failed to read WAV samples");
      for( size_t i = 0; i < frames; i++ )
        samples[offset + i] = ( (long)chunk[i] + 32768L ) / 256;
      offset += frames;
    }
  } catch( ... ) {
    libspectrum_wav_reader_close( reader );
    throw;
  }
  if( libspectrum_wav_reader_close( reader ) )
    throw audio2tape_exception("failed to close WAV file");

  libspectrum_byte *buffer = &samples[0];
  sample_rate = rate;

  for( libspectrum_byte* byte = buffer; byte < buffer+length; byte++ ) {
    amplitude_frequency_table[*byte]++;
  }

  interpolator upsampler( buffer, length, sample_rate,
                          source_machine_hz );

  libspectrum_byte last_val =
    edge_detector->get_level( upsampler.get_sample(0) );

  unsigned int val = 0;

  for( double i = 0; i < upsampler.get_length(); i++ ) {
    libspectrum_byte raw_val = upsampler.get_sample(i);
    libspectrum_byte new_val = edge_detector->get_level( raw_val );
    if( last_val != new_val ) {
      pulses.push_back(val);
      val = 0;
      last_val = new_val;
    }
    val++;
  }

  // and the last pulse
  pulses.push_back(val);

  if( show_stats ) display_stats();
}

soundfile::~soundfile()
{
}

const pulse_list&
soundfile::get_pulse_list()
{
  return pulses;
}

void
soundfile::display_stats()
{
  int i, j;
  std::cout << "Frequency table:\n";
  for( i = 0; i < 32; i++ ) {
    unsigned int subtotal = 0;
    for( j = 0; j < 8; j++ ) {
      subtotal += amplitude_frequency_table[i*8+j];
    }
    std::cout << std::setw(3) << i*8 << " - " << std::setw(3) << i*8+7 << " | "
      << subtotal << "\n";
  }
}

void
soundfile::get_tape_block( libspectrum_tape *tape, double start_tstates,
                           double end_tstates )
{
  if( start_tstates >= end_tstates ) return;

  // Worst case we will write all pulses and they are all larger than 256
  // tstates
  libspectrum_byte *data = (libspectrum_byte *)malloc( pulses.size()*5 );
  size_t data_used = 0;
  
  libspectrum_tape_block *block =
      libspectrum_tape_block_alloc( LIBSPECTRUM_TAPE_BLOCK_RLE_PULSE );

  unsigned int tstates_per_sample = 1;
  if( sample_rate > 0 && source_machine_hz > sample_rate )
    tstates_per_sample = (unsigned int)( source_machine_hz / sample_rate );

  libspectrum_tape_block_set_scale( block, tstates_per_sample );

  // Find start of relevant section of pulse_list
  double tstates = 0;
  pulse_list::const_iterator i;
  for( i = pulses.begin(); i != pulses.end() && tstates < start_tstates;
       i++ ) {
    tstates += *i;
  }

  double balance = 0;

  // while position < end_tstates
  while( i != pulses.end() && tstates < end_tstates ) {
    balance += *i;
    unsigned int pulse =
      (unsigned int)( balance / tstates_per_sample );
    if( !pulse ) pulse = 1;
    balance -= (double)pulse * tstates_per_sample;

    // Convert unsigned int pulse to byte w/zero marking pulses bigger than 256
    // which are LSB unsigned ints then write pulse to pulse buffer
    if( pulse <= 0xff ) {
      data[ data_used++ ] = pulse;
    } else {
      data[ data_used++ ] = 0;
      data[ data_used++ ] = ( pulse & 0x000000ff )      ;
      data[ data_used++ ] = ( pulse & 0x0000ff00 ) >>  8;
      data[ data_used++ ] = ( pulse & 0x00ff0000 ) >> 16;
      data[ data_used++ ] = ( pulse & 0xff000000 ) >> 24;
    }
    tstates += *i++;
  }
  std::cout << "data_used:" << data_used << "\n";
  if( data_used ) {
    libspectrum_tape_block_set_data_length( block, data_used );
    libspectrum_tape_block_set_data( block, data );

    libspectrum_tape_append_block( tape, block );
  } else {
    libspectrum_tape_block_free( block );
    free( data );
  }
}
