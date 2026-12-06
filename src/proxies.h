/*
**      include-tidy -- #include tidier
**      src/proxies.h
**
**      Copyright (C) 2026  Paul J. Lucas
**
**      This program is free software: you can redistribute it and/or modify
**      it under the terms of the GNU General Public License as published by
**      the Free Software Foundation, either version 3 of the License, or
**      (at your option) any later version.
**
**      This program is distributed in the hope that it will be useful,
**      but WITHOUT ANY WARRANTY; without even the implied warranty of
**      MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**      GNU General Public License for more details.
**
**      You should have received a copy of the GNU General Public License
**      along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef tidy_proxies_h
#define tidy_proxies_h

/**
 * @file
 * Declares functions for include proxies.
 */

// local
#include "pjl_config.h"
#include "source.h"

/**
 * @defgroup tidy-proxies-group Include Proxies
 * Functions for include proxies.
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

/**
 * Initializes the implicit include proxies for the translation unit.
 *
 * @param source The source file being tidied.
 *
 * @sa includes_init()
 */
void implicit_proxies_init( tidy_source const *source );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_proxies_h */
/* vim:set et sw=2 ts=2: */
