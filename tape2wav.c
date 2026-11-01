/* tape2wav.c: Convert tape files (tzx, tap, etc.) to .wav files
   Copyright (c) 2007-2026 Fredrick Meunier
   Copyright (c) 2014-2015 Sergio Baldovi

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

#include "config.h"

#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include "libspectrum.h"

#include "compat.h"
#include "utils.h"

#define PROGRAM_NAME "tape2wav"

static void show_help( void );
static void show_version( void );
static int read_tape( char *filename, libspectrum_tape **tape );
static int write_tape( char *filename, libspectrum_tape *tape );

char *progname;
int sample_rate = 44100;

int
main( int argc, char **argv )
{
  int c, error = 0;
  libspectrum_tape *tzx;

  progname = argv[0];

  struct option long_options[] = {
    { "help", 0, NULL, 'h' },
    { "version", 0, NULL, 'V' },
    { 0, 0, 0, 0 }
  };

  while( ( c = getopt_long( argc, argv, "r:hV", long_options, NULL ) ) != -1 ) {

    switch( c ) {

    case 'r':
      sample_rate = abs( atoi( optarg ) );
      if( !sample_rate ) {
        fprintf( stderr, "%s: invalid sample rate `%s'\n", progname, optarg );
        error = 1;
      }
      break;
    case 'h': show_help(); return 0;
    case 'V': show_version(); return 0;

    case '?':
      /* getopt prints an error message to stderr */
      error = 1;
      break;

    default:
      error = 1;
      fprintf( stderr, "%s: unknown option `%c'\n", progname, (char) c );
      break;

    }

  }

  argc -= optind;
  argv += optind;

  if( error ) {
    fprintf( stderr, "Try `%s --help' for more information.\n", progname );
    return error;
  }

  if( argc < 2 ) {
    fprintf( stderr,
             "%s: usage: %s [-r rate] <infile> <outfile>\n",
             progname,
	     progname );
    fprintf( stderr, "Try `%s --help' for more information.\n", progname );
    return 1;
  }

  error = init_libspectrum(); if( error ) return error;

  if( read_tape( argv[0], &tzx ) ) return 1;

  if( write_tape( argv[1], tzx ) ) {
    libspectrum_tape_free( tzx );
    return 1;
  }

  libspectrum_tape_free( tzx );

  return 0;
}

static void
show_version( void )
{
  printf(
    PROGRAM_NAME " (" PACKAGE ") " PACKAGE_VERSION "\n"
    "Copyright (c) 2007 Fredrick Meunier\n"
    "License GPLv2+: GNU GPL version 2 or later "
    "<http://gnu.org/licenses/gpl.html>\n"
    "This is free software: you are free to change and redistribute it.\n"
    "There is NO WARRANTY, to the extent permitted by law.\n" );
}

static void
show_help( void )
{
  printf(
    "Usage: %s [OPTION] <infile> <outfile>\n"
    "Converts ZX Spectrum tape images to audio files.\n"
    "\n"
    "Options:\n"
    "  -r <sample rate>  Set the sample rate for the target wav file. Defaults to\n"
    "                    44100 Hz.\n"
    "  -h, --help     Display this help and exit.\n"
    "  -V, --version  Output version information and exit.\n"
    "\n"
    "Report %s bugs to <%s>\n"
    "%s home page: <%s>\n"
    "For complete documentation, see the manual page of %s.\n",
    progname,
    PROGRAM_NAME, PACKAGE_BUGREPORT, PACKAGE_NAME, PACKAGE_URL, PROGRAM_NAME
  );
}

static int
read_tape( char *filename, libspectrum_tape **tape )
{
  libspectrum_file file;

  if( read_file( filename, &file ) ) return 1;

  *tape = libspectrum_tape_alloc();

  if( libspectrum_tape_read( *tape, file.buffer, file.length, file.type,
                             file.filename ) ) {
    libspectrum_file_clear( &file );
    return 1;
  }

  libspectrum_file_clear( &file );

  return 0;
}

static int
write_tape( char *filename, libspectrum_tape *tape )
{
  libspectrum_buffer *sample_buffer;
  libspectrum_byte *sample_data;
  size_t tape_length = 0;
  size_t terminal_pulse_length;
  libspectrum_byte terminal_level;
  libspectrum_error error;
  short level = 0; /* The last level output to this block */
  libspectrum_tape_edge edge = { 0 };
  libspectrum_dword balance_tstates = 0;
  libspectrum_wav_writer *writer = NULL;
  const char *output_filename = filename;
  int res = 1;

  unsigned int scale = 3500000/sample_rate;

  sample_buffer = libspectrum_buffer_alloc();
  sample_data = NULL;

  while( !(edge.flags & LIBSPECTRUM_TAPE_FLAGS_TAPE) ) {
    libspectrum_dword pulse_length = 0;

    error = libspectrum_tape_get_next_edge( &edge, tape );
    if( error != LIBSPECTRUM_ERROR_NONE ) {
      libspectrum_buffer_free( sample_buffer );
      return 1;
    }

    level = edge.level;

    balance_tstates += edge.tstates;

    if( edge.transition == LIBSPECTRUM_TAPE_TRANSITION_NONE ) continue;

    pulse_length = balance_tstates / scale;
    balance_tstates = balance_tstates % scale;

    /* TZXs produced by snap2tzx have very tight tolerances, err on the side of
       producing a pulse that is too long rather than too short */
    if( balance_tstates > scale>>1 ) {
      pulse_length++;
      balance_tstates = 0;
    }

    libspectrum_buffer_set( sample_buffer, level ? 0xff : 0x00,
                            pulse_length );
  }

  /* libspectrum signals end of tape with a zero-duration edge when there
     is no trailing pause. Render samples for that edge to finish the last
     pulse with an opposite level for at least 1ms before returning low. */
  tape_length = libspectrum_buffer_get_data_size( sample_buffer );
  sample_data = libspectrum_buffer_get_data( sample_buffer );
  if( tape_length && !edge.tstates ) {
    terminal_pulse_length = ( sample_rate + 999 ) / 1000;
    terminal_level = sample_data[ tape_length - 1 ] ? 0x00 : 0xff;
    libspectrum_buffer_set( sample_buffer, terminal_level,
                            terminal_pulse_length );
    if( terminal_level ) libspectrum_buffer_set( sample_buffer, 0x00, 1 );
  }

  tape_length = libspectrum_buffer_get_data_size( sample_buffer );
  sample_data = libspectrum_buffer_get_data( sample_buffer );
  if( strncmp( filename, "-", 1 ) == 0 ) {
    if( isatty( fileno( stdout ) ) ) {
      fprintf( stderr, "%s: won't output binary data to a terminal\n",
               progname );
      goto out;
    }
    output_filename = NULL;
  }

  if( libspectrum_wav_writer_open( &writer, output_filename, sample_rate,
                                  LIBSPECTRUM_WAV_SAMPLE_UNSIGNED_8,
                                  tape_length ) ) goto out;

  res = libspectrum_wav_writer_write( writer, sample_data, tape_length );
  error = libspectrum_wav_writer_close( writer );
  if( !res ) res = error;

out:

  libspectrum_buffer_free( sample_buffer );

  return res;
}
