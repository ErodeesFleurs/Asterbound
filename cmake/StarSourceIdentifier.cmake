function(star_source_identifier source_root output_var)
  set(${output_var} "unknown" PARENT_SCOPE)
  set(git_marker "${source_root}/.git")
  if(NOT EXISTS "${git_marker}")
    return()
  endif()

  find_package(Git QUIET)
  if(NOT Git_FOUND)
    return()
  endif()

  # Explicitly select this checkout, including a linked worktree's .git file.
  execute_process(
    COMMAND
      "${GIT_EXECUTABLE}" "--git-dir=${git_marker}" rev-parse --verify
      "HEAD^{commit}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE revision
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
  )
  if(result STREQUAL "0")
    set(${output_var} "${revision}" PARENT_SCOPE)
  endif()

  execute_process(
    COMMAND
      "${GIT_EXECUTABLE}" "--git-dir=${git_marker}" symbolic-ref --quiet HEAD
    RESULT_VARIABLE result
    OUTPUT_VARIABLE head_ref
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
  )
  set(refs_to_watch HEAD)
  if(result STREQUAL "0")
    string(REPLACE ";" "\\;" head_ref "${head_ref}")
    list(APPEND refs_to_watch "${head_ref}" packed-refs)
  endif()

  if(NOT IS_DIRECTORY "${git_marker}")
    set_property(
      DIRECTORY
      APPEND
      PROPERTY CMAKE_CONFIGURE_DEPENDS "${git_marker}"
    )
  endif()
  foreach(ref IN LISTS refs_to_watch)
    execute_process(
      COMMAND
        "${GIT_EXECUTABLE}" "--git-dir=${git_marker}" rev-parse --git-path
        "${ref}"
      WORKING_DIRECTORY "${source_root}"
      RESULT_VARIABLE result
      OUTPUT_VARIABLE ref_path
      OUTPUT_STRIP_TRAILING_WHITESPACE
      ERROR_QUIET
    )
    if(NOT result STREQUAL "0")
      continue()
    endif()
    cmake_path(ABSOLUTE_PATH ref_path BASE_DIRECTORY "${source_root}" NORMALIZE)
    if(ref STREQUAL "packed-refs" AND NOT EXISTS "${ref_path}")
      continue()
    endif()
    # A commit on a packed branch creates a loose ref. Watch the nearest
    # existing directory until the loose ref exists, not its missing path.
    while(NOT EXISTS "${ref_path}")
      cmake_path(GET ref_path PARENT_PATH ref_path)
    endwhile()
    string(REPLACE ";" "\\;" ref_path "${ref_path}")
    set_property(
      DIRECTORY
      APPEND
      PROPERTY CMAKE_CONFIGURE_DEPENDS "${ref_path}"
    )
  endforeach()
endfunction()
