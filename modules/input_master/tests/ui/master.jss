# The master as an input (issue #84): the input in use here (the only input here). The mic key: its page, what it is,
# never heard (the core keeps the input channel off the master: it would hear itself). Run: jimos module test
# input_master. Golden: golden/master.png, looked at before committing.

wait 700ms
expect log os: input: master
press mic
wait 50ms
expect ui bar.crumbs == input / master
expect ui input.master == what the unit plays
expect ui bar.status == master
expect screen golden/master.png

down help                                      # help: what it is
expect ui help == input / master
up help
