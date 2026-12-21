# The UI kit's widget gallery (issue #112): test.gallery, a page for each of jim/ui.h's widgets, a golden of each.
# docs/ui-gallery.md shows these goldens: a change to a widget's look shows here first. Orange turns the pages.
# Run: jimos test gallery; after changing a widget on purpose, jimos test --update-goldens gallery and look at each.
boot seed tests
module load build:jmod/test/test.gallery.jmod
wait 100ms
down shift
press help
up shift
turn enc4 4
press enc4                       # the utilities, by name: card, count, gallery
turn enc4 2
expect ui list.selected == gallery
press enc4
wait 500ms                       # the icons' motion at a fixed time
expect ui gallery == text
expect ui bar.crumbs == gallery / text
expect screen golden/gallery-text.png
turn enc4 1
expect ui gallery == blocks
expect ui bar.crumbs == gallery / blocks
expect screen golden/gallery-blocks.png
turn enc4 1
expect ui gallery == picture
expect ui bar.crumbs == gallery / picture
expect screen golden/gallery-picture.png
turn enc4 1
expect ui gallery == list
expect ui bar.crumbs == gallery / list
expect screen golden/gallery-list.png
turn enc4 1
expect ui gallery == columns
expect ui bar.crumbs == gallery / columns
expect screen golden/gallery-columns.png
turn enc4 1
expect ui gallery == modal
expect ui bar.crumbs == gallery / modal
expect screen golden/gallery-modal.png
turn enc4 1
expect ui gallery == pages
expect ui bar.crumbs == gallery / pages
expect screen golden/gallery-pages.png
turn enc4 1
expect ui gallery == scope
expect ui bar.crumbs == gallery / scope
expect screen golden/gallery-scope.png
turn enc4 1
expect ui gallery == colours
expect ui bar.crumbs == gallery / colours
expect screen golden/gallery-colours.png
turn enc4 1
expect ui gallery == icons
expect ui bar.crumbs == gallery / icons
expect screen golden/gallery-icons.png
turn enc4 1
expect ui gallery == keys
expect ui bar.crumbs == gallery / keys
expect screen golden/gallery-keys.png
turn enc4 1
expect ui gallery == marks
expect ui bar.crumbs == gallery / marks
expect screen golden/gallery-marks.png
turn enc4 1
expect ui gallery == help
expect ui bar.crumbs == gallery / help
expect screen golden/gallery-help.png
turn enc4 1
expect ui gallery == empty
expect ui bar.crumbs == gallery / empty
expect screen golden/gallery-empty.png
turn enc4 1
expect ui gallery == confirm
expect ui bar.crumbs == gallery / confirm
expect screen golden/gallery-confirm.png
turn enc4 1
expect ui gallery == ask
expect ui bar.crumbs == gallery / ask
expect screen golden/gallery-ask.png
turn enc4 1
expect ui gallery == pop-up
expect ui bar.crumbs == gallery / pop-up
expect screen golden/gallery-pop-up.png
turn enc4 1
expect ui gallery == pop-up marks
expect ui bar.crumbs == gallery / pop-up marks
expect screen golden/gallery-pop-up-marks.png
turn enc4 1
expect ui gallery == text entry
expect ui bar.crumbs == gallery / text entry
expect screen golden/gallery-text-entry.png
turn enc4 1
expect ui gallery == logo
expect ui bar.crumbs == gallery / logo
expect screen golden/gallery-logo.png
turn enc4 1                      # the last page stays
expect ui gallery == logo
press enc1                       # a blue click goes back to the utilities
expect ui list.selected == gallery
