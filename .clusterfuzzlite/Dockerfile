# Pinned by digest so a build uses exactly the image that was reviewed; Dependabot
# (.github/dependabot.yml) proposes the new digest when the image moves.
FROM gcr.io/oss-fuzz-base/base-builder@sha256:2746059e813327461cb39b5002d7297e9ee6a7294c8de4413102db192a5b8d5f
RUN apt-get update && apt-get install -y --no-install-recommends liblz4-dev zip
COPY . $SRC/abm-io
WORKDIR $SRC/abm-io
COPY .clusterfuzzlite/build.sh $SRC/
