# SPDX-License-Identifier: Apache-2.0
# The build step that runs abm-gen (docs/GENERATOR.md, "The build step").
# Included by abm-io's own build and installed with its CMake package, so that
# find_package(abmio) brings both functions:
#
#   abmio_generate_descriptions(<target> HEADERS <header>... [options])
#     describes the agent and behaviour classes in the headers;
#   abmio_biodynamo_descriptions(<target> BIODYNAMO_INCLUDE_DIR <dir> [HEADERS <header>...] [options])
#     does the same with BioDynaMo's own classes, its side file and abmio/biodynamo.h added.
#
# Their names, arguments and outputs are part of the interface shared with the
# BioDynaMo fork, which changes only by a pair of pull requests (decision 15 of
# docs/RATIONALE.md).
include_guard(GLOBAL)

# Where abm-gen and BioDynaMo's side file are: set by abmioConfig.cmake in an
# installation, taken from the source tree otherwise.
if(NOT ABMIO_GEN_SCRIPT)
  set(ABMIO_GEN_SCRIPT ${CMAKE_CURRENT_LIST_DIR}/../tools/abm-gen/abm_gen.py)
endif()
if(NOT ABMIO_GEN_REQUIREMENTS)
  set(ABMIO_GEN_REQUIREMENTS ${CMAKE_CURRENT_LIST_DIR}/../tools/abm-gen/requirements.txt)
endif()
if(NOT ABMIO_GEN_BIODYNAMO_SIDE)
  set(ABMIO_GEN_BIODYNAMO_SIDE ${CMAKE_CURRENT_LIST_DIR}/../tools/abm-gen/biodynamo/side.yaml)
endif()

# BioDynaMo's agent and behaviour classes, relative to its include directory:
# every behaviour a model may attach must be in the list of behaviours.
set(ABMIO_BIODYNAMO_HEADERS
    core/agent/cell.h core/agent/spherical_agent.h
    neuroscience/neuron_soma.h neuroscience/neurite_element.h
    core/behavior/gene_regulation.h core/behavior/chemotaxis.h
    core/behavior/regulatory_network.h core/behavior/secretion.h
    core/behavior/stateless_behavior.h core/behavior/growth_division.h)

# A Python 3 with abm-gen's packages, checked once per build tree.
function(_abmio_generator_python out)
  if(NOT Python3_EXECUTABLE)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
  endif()
  if(NOT ABMIO_GEN_PYTHON_CHECKED STREQUAL Python3_EXECUTABLE)
    execute_process(COMMAND ${Python3_EXECUTABLE} -c "import clang.cindex, yaml"
                    RESULT_VARIABLE failed ERROR_VARIABLE why)
    if(failed)
      message(FATAL_ERROR "abm-gen needs the libclang and PyYAML packages in ${Python3_EXECUTABLE}:\n"
                          "  ${Python3_EXECUTABLE} -m pip install --require-hashes -r ${ABMIO_GEN_REQUIREMENTS}\n"
                          "or point Python3_EXECUTABLE at a Python that has them. Python said:\n${why}")
    endif()
    set(ABMIO_GEN_PYTHON_CHECKED ${Python3_EXECUTABLE} CACHE INTERNAL "")
  endif()
  set(${out} ${Python3_EXECUTABLE} PARENT_SCOPE)
endfunction()

# DEPFILE lets the generator name every header it read, so that a change in any
# of them regenerates the output. CMP0116 is set here, at definition, so that
# the call does not depend on the caller's policies.
if(POLICY CMP0116)
  cmake_policy(PUSH)
  cmake_policy(SET CMP0116 NEW)
endif()
function(abmio_generate_descriptions target)
  cmake_parse_arguments(PARSE_ARGV 1 G "" "OUTPUT;CXX;STD;AGENT_MACRO;BEHAVIOR_MACRO;OUTPUT_VARIABLE"
                        "HEADERS;SIDE;INCLUDES;FLAGS")
  if(G_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "abmio_generate_descriptions: unknown arguments ${G_UNPARSED_ARGUMENTS}")
  endif()
  if(NOT TARGET ${target})
    message(FATAL_ERROR "abmio_generate_descriptions: no target ${target}")
  endif()
  if(NOT G_HEADERS)
    message(FATAL_ERROR "abmio_generate_descriptions(${target}): no HEADERS")
  endif()
  if(NOT G_OUTPUT)
    set(G_OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/abmio/${target}/abmio_descriptions.h)
  endif()
  if(NOT G_CXX)
    set(G_CXX ${CMAKE_CXX_COMPILER})
  endif()
  _abmio_generator_python(python)

  set(headers "")
  foreach(h IN LISTS G_HEADERS)
    get_filename_component(h ${h} ABSOLUTE BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
    list(APPEND headers ${h})
  endforeach()
  set(args --out ${G_OUTPUT} --cxx ${G_CXX})
  foreach(s IN LISTS G_SIDE)
    get_filename_component(s ${s} ABSOLUTE BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
    list(APPEND args --side ${s})
  endforeach()
  # By default the output includes each header by its absolute path, which
  # every compilation finds; INCLUDES names them as the target's sources do.
  if(NOT G_INCLUDES)
    set(G_INCLUDES ${headers})
  endif()
  foreach(i IN LISTS G_INCLUDES)
    list(APPEND args --include ${i})
  endforeach()
  if(G_AGENT_MACRO)
    list(APPEND args --agent-macro ${G_AGENT_MACRO})
  endif()
  if(G_BEHAVIOR_MACRO)
    list(APPEND args --behavior-macro ${G_BEHAVIOR_MACRO})
  endif()
  # The target's own include directories and definitions, its dependencies'
  # included, as it will be compiled; then FLAGS.
  set(std ${G_STD})
  if(NOT std)
    set(prop "$<TARGET_PROPERTY:${target},CXX_STANDARD>")
    set(std "$<IF:$<BOOL:${prop}>,c++${prop},c++17>")
  endif()
  set(incs "$<TARGET_PROPERTY:${target},INCLUDE_DIRECTORIES>")
  set(defs "$<TARGET_PROPERTY:${target},COMPILE_DEFINITIONS>")
  set(depargs "")
  if(CMAKE_GENERATOR MATCHES "Ninja|Makefiles" OR CMAKE_VERSION VERSION_GREATER_EQUAL 3.21)
    set(depfile ${G_OUTPUT}.d)
    list(APPEND args --depfile ${depfile})
    set(depargs DEPFILE ${depfile})
  endif()
  get_filename_component(outdir ${G_OUTPUT} DIRECTORY)
  add_custom_command(
    OUTPUT ${G_OUTPUT}
    COMMAND ${python} ${ABMIO_GEN_SCRIPT} ${args} --std ${std} ${headers} --
            "$<$<BOOL:${incs}>:-I$<JOIN:${incs},;-I>>" "$<$<BOOL:${defs}>:-D$<JOIN:${defs},;-D>>" ${G_FLAGS}
    DEPENDS ${ABMIO_GEN_SCRIPT} ${headers} ${G_SIDE}
    ${depargs}
    COMMENT "abm-gen: describing the types of ${target}"
    COMMAND_EXPAND_LISTS VERBATIM)
  target_sources(${target} PRIVATE ${G_OUTPUT})
  target_include_directories(${target} PRIVATE ${outdir})
  if(G_OUTPUT_VARIABLE)
    set(${G_OUTPUT_VARIABLE} ${G_OUTPUT} PARENT_SCOPE)
  endif()
endfunction()
if(POLICY CMP0116)
  cmake_policy(POP)
endif()

function(abmio_biodynamo_descriptions target)
  cmake_parse_arguments(PARSE_ARGV 1 B "" "BIODYNAMO_INCLUDE_DIR;OUTPUT;CXX;STD;OUTPUT_VARIABLE"
                        "HEADERS;SIDE;INCLUDES;FLAGS")
  if(B_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "abmio_biodynamo_descriptions: unknown arguments ${B_UNPARSED_ARGUMENTS}")
  endif()
  if(NOT B_BIODYNAMO_INCLUDE_DIR OR NOT EXISTS ${B_BIODYNAMO_INCLUDE_DIR}/core/agent/cell.h)
    message(FATAL_ERROR "abmio_biodynamo_descriptions(${target}): BIODYNAMO_INCLUDE_DIR must be the "
                        "directory holding core/agent/cell.h, not '${B_BIODYNAMO_INCLUDE_DIR}'")
  endif()
  set(headers "")
  foreach(h IN LISTS ABMIO_BIODYNAMO_HEADERS)
    list(APPEND headers ${B_BIODYNAMO_INCLUDE_DIR}/${h})
  endforeach()
  set(model "")
  foreach(h IN LISTS B_HEADERS)
    get_filename_component(h ${h} ABSOLUTE BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR})
    list(APPEND model ${h})
  endforeach()
  if(NOT B_INCLUDES)
    set(B_INCLUDES ${model})
  endif()
  # BioDynaMo's headers as its own sources include them, the model's, and the
  # declarations of BioDynaMo's types, which come after BioDynaMo's headers.
  set(pass "")
  foreach(k OUTPUT CXX STD OUTPUT_VARIABLE)
    if(B_${k})
      list(APPEND pass ${k} ${B_${k}})
    endif()
  endforeach()
  abmio_generate_descriptions(${target} HEADERS ${headers} ${model}
    SIDE ${ABMIO_GEN_BIODYNAMO_SIDE} ${B_SIDE}
    INCLUDES ${ABMIO_BIODYNAMO_HEADERS} ${B_INCLUDES} abmio/biodynamo.h
    FLAGS ${B_FLAGS} ${pass})
  if(B_OUTPUT_VARIABLE)
    set(${B_OUTPUT_VARIABLE} ${${B_OUTPUT_VARIABLE}} PARENT_SCOPE)
  endif()
endfunction()
