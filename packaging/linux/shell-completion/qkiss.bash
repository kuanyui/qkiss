# bash completion of qkiss.
# - bash-completion loads it on demand from `/usr/share/bash-completion/completions/qkiss`.
# - Keep the options in sync with `main.cpp` and `MainAppSandbox::addOptionsToCommandLineParser()`.
_qkiss()
{
    local cur prev words cword split
    _init_completion -s || return

    case $prev in
        --allow-path-ro | --allow-path-rw)
            _filedir
            return
            ;;
    esac
    $split && return

    if [[ $cur == -* ]]; then
        COMPREPLY=($(compgen -W '-h --help --help-all -v --version --deny-network --enable-filesystem-sandbox --allow-path-ro --allow-path-rw' -- "$cur"))
        return
    fi
    _filedir '@(lzh|cnf)'   # `_filedir` also matches the upper case (e.g. `.LZH`), and offers folders.
}
complete -F _qkiss qkiss
